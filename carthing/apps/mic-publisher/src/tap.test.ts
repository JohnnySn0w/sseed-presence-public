/// <reference types="bun-types" />
import { describe, expect, test } from 'bun:test';

import { parseFrame, readField, readText, readVad, topicKind } from './tap';

// ------------------------------------------------------------- parseFrame

describe('parseFrame', () => {
  test('parses a well-formed frame with envelope + data', () => {
    const raw = JSON.stringify({
      topic: 'echo/s1/tap/vad',
      payload: { envelope: { seq: 1 }, data: { probability: 0.7, active: true } },
    });
    const frame = parseFrame(raw);
    expect(frame?.topic).toBe('echo/s1/tap/vad');
    expect(frame?.payload.data).toEqual({ probability: 0.7, active: true });
  });

  test('accepts a frame with an empty payload -- untrusted publisher can omit it', () => {
    const raw = JSON.stringify({ topic: 'echo/s1/tap/vad' });
    const frame = parseFrame(raw);
    expect(frame?.topic).toBe('echo/s1/tap/vad');
    expect(frame?.payload).toEqual({});
  });

  test('rejects a non-JSON string', () => {
    expect(parseFrame('not json at all')).toBeNull();
  });

  test('rejects a JSON primitive at the top level', () => {
    expect(parseFrame('"just a string"')).toBeNull();
    expect(parseFrame('42')).toBeNull();
    expect(parseFrame('true')).toBeNull();
    expect(parseFrame('null')).toBeNull();
  });

  test('rejects a frame missing the topic', () => {
    expect(parseFrame(JSON.stringify({ payload: { data: {} } }))).toBeNull();
  });

  test('rejects a frame with a non-string topic', () => {
    expect(parseFrame(JSON.stringify({ topic: 42, payload: {} }))).toBeNull();
  });

  test('coerces a non-object payload to {} rather than dropping the whole frame', () => {
    // an emitter that sends `payload: null` still delivers a valid topic --
    // don't lose the semantic just because a nested field is malformed
    const frame = parseFrame(JSON.stringify({ topic: 'echo/s1/tap/vad', payload: null }));
    expect(frame?.payload).toEqual({});
  });
});

// -------------------------------------------------------------- topicKind

describe('topicKind', () => {
  test('classifies the three known suffixes', () => {
    expect(topicKind('echo/carthing/tap/vad')).toBe('vad');
    expect(topicKind('echo/carthing/tap/stt_partial')).toBe('stt_partial');
    expect(topicKind('echo/carthing/tap/stt')).toBe('stt');
  });

  test('classifies unknown topics as other', () => {
    expect(topicKind('echo/carthing/tap/tts')).toBe('other');
    expect(topicKind('echo/carthing/tap/utterance')).toBe('other');
    expect(topicKind('some/other/topic')).toBe('other');
    expect(topicKind('')).toBe('other');
  });

  test('does not match a stt_partial prefix inside stt', () => {
    // suffix-only match -- topic "echo/x/tap/stt" must not classify as
    // stt_partial just because the substring appears elsewhere
    expect(topicKind('echo/x/tap/stt')).toBe('stt');
  });

  test('accepts any session id in the middle path', () => {
    expect(topicKind('echo/a1b2c3d4-e5f6/tap/vad')).toBe('vad');
    expect(topicKind('echo//tap/vad')).toBe('vad');
  });
});

// -------------------------------------------------------------- readField

describe('readField', () => {
  test('prefers payload.data.<field> over flat payload.<field>', () => {
    const payload = { data: { partial_text: 'nested' }, partial_text: 'flat' };
    expect(readField(payload, 'partial_text')).toBe('nested');
  });

  test('falls back to flat payload when data is missing the field', () => {
    const payload = { data: {}, partial_text: 'flat only' };
    expect(readField(payload, 'partial_text')).toBe('flat only');
  });

  test('returns undefined when neither shape carries the field', () => {
    expect(readField({}, 'partial_text')).toBeUndefined();
    expect(readField({ data: null }, 'partial_text')).toBeUndefined();
  });

  test('handles a non-object data (fails open rather than throwing)', () => {
    expect(readField({ data: 'oops' }, 'partial_text')).toBeUndefined();
  });
});

// ----------------------------------------------------------------- readVad

describe('readVad', () => {
  test('reads probability + active from data', () => {
    expect(readVad({ data: { probability: 0.72, active: true } })).toEqual({
      active: true,
      probability: 0.72,
    });
  });

  test('clamps probability outside [0,1] rather than passing garbage to the render', () => {
    expect(readVad({ data: { probability: 1.7, active: true } }).probability).toBe(1);
    expect(readVad({ data: { probability: -0.3, active: true } }).probability).toBe(0);
  });

  test('derives active from probability threshold when boolean is absent', () => {
    // 0.5 exactly counts as active -- match silero VAD's own default threshold
    expect(readVad({ data: { probability: 0.5 } }).active).toBe(true);
    expect(readVad({ data: { probability: 0.4999 } }).active).toBe(false);
    expect(readVad({ data: { probability: 0.7 } }).active).toBe(true);
  });

  test('defaults to zero probability when nothing usable is sent', () => {
    expect(readVad({})).toEqual({ active: false, probability: 0 });
    expect(readVad({ data: {} })).toEqual({ active: false, probability: 0 });
    expect(readVad({ data: { probability: 'oops' } })).toEqual({ active: false, probability: 0 });
  });

  test('respects an explicit active=false even at high probability', () => {
    // some VAD adapters emit probability + a debounced active flag; the
    // active flag is the authoritative one when it's a real boolean
    expect(readVad({ data: { probability: 0.9, active: false } })).toEqual({
      active: false,
      probability: 0.9,
    });
  });
});

// ---------------------------------------------------------------- readText

describe('readText', () => {
  test('reads and trims the primary field', () => {
    expect(readText({ data: { partial_text: '  hello  ' } }, 'partial_text')).toBe('hello');
  });

  test('falls back to the secondary field when primary is missing', () => {
    expect(readText({ data: { text: 'from text' } }, 'partial_text', 'text')).toBe('from text');
  });

  test('returns empty string when neither field is present', () => {
    expect(readText({ data: {} }, 'partial_text', 'text')).toBe('');
    expect(readText({}, 'partial_text')).toBe('');
  });

  test('treats a whitespace-only string as absent', () => {
    // don't hand the render a "content-shaped" empty line
    expect(readText({ data: { partial_text: '   ' } }, 'partial_text', 'text')).toBe('');
    expect(readText({ data: { partial_text: '   ', text: 'has content' } }, 'partial_text', 'text')).toBe(
      'has content',
    );
  });

  test('ignores non-string values in the primary + fallback slots', () => {
    expect(readText({ data: { partial_text: 42, text: 'fallback' } }, 'partial_text', 'text')).toBe(
      'fallback',
    );
    expect(readText({ data: { partial_text: null } }, 'partial_text')).toBe('');
  });
});
