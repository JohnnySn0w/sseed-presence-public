/// <reference types="bun-types" />
import { describe, expect, test } from 'bun:test';
import { DEFAULT_SOURCE, detailText, initialPresence, nextFocusedSource, parsePresence, sourceKey } from './presence';

describe('parsePresence', () => {
  test('parses a well-formed frame', () => {
    const now = 1000;
    const frame = parsePresence(JSON.stringify({ state: 'working', label: 'arc 12', detail: 'building', source: 'agent_a' }), now);
    expect(frame).toEqual({
      state: 'working',
      label: 'arc 12',
      detail: 'building',
      source: 'agent_a',
      recent_text: null,
      at: now,
    });
  });

  test('drops an unknown state rather than rendering it', () => {
    expect(parsePresence(JSON.stringify({ state: 'bogus' }), 1000)).toBeNull();
  });

  test('drops invalid JSON', () => {
    expect(parsePresence('not json', 1000)).toBeNull();
  });

  test('drops a non-object JSON value', () => {
    expect(parsePresence('"just a string"', 1000)).toBeNull();
    expect(parsePresence('42', 1000)).toBeNull();
    expect(parsePresence('null', 1000)).toBeNull();
  });

  test('treats a missing state as invalid', () => {
    expect(parsePresence(JSON.stringify({ label: 'no state here' }), 1000)).toBeNull();
  });

  test('trims and caps optional string fields, dropping empty strings to null', () => {
    const longDetail = 'x'.repeat(500);
    const frame = parsePresence(
      JSON.stringify({ state: 'idle', label: '  padded  ', detail: longDetail, source: '   ' }),
      1000,
    );
    expect(frame?.label).toBe('padded');
    expect(frame?.detail).toHaveLength(200);
    expect(frame?.source).toBeNull();
  });

  test('accepts a frame with only state present', () => {
    const frame = parsePresence(JSON.stringify({ state: 'idle' }), 1000);
    expect(frame).toEqual({ state: 'idle', label: null, detail: null, source: null, recent_text: null, at: 1000 });
  });

  test('parses recent_text when present, preserving internal newlines', () => {
    const frame = parsePresence(
      JSON.stringify({ state: 'working', recent_text: 'line one\nline two\nline three' }),
      1000,
    );
    expect(frame?.recent_text).toBe('line one\nline two\nline three');
  });

  test('treats an absent recent_text as null', () => {
    const frame = parsePresence(JSON.stringify({ state: 'idle' }), 1000);
    expect(frame?.recent_text).toBeNull();
  });

  test('drops a non-string recent_text to null', () => {
    const frame = parsePresence(JSON.stringify({ state: 'idle', recent_text: 12345 }), 1000);
    expect(frame?.recent_text).toBeNull();
  });

  test('caps recent_text well above the label/detail cap, but still bounded', () => {
    const longText = 'x'.repeat(5000);
    const frame = parsePresence(JSON.stringify({ state: 'idle', recent_text: longText }), 1000);
    expect(frame?.recent_text?.length).toBeLessThan(5000);
    expect(frame?.recent_text?.length).toBeGreaterThan(200); // must not use the label/detail 200-char cap
  });
});

describe('detailText', () => {
  test('returns recent_text unchanged when present', () => {
    expect(detailText('line one\nline two')).toBe('line one\nline two');
  });

  test('falls back to a placeholder when null', () => {
    expect(detailText(null)).toBe('no recent activity');
  });
});

describe('sourceKey', () => {
  test('returns the source when present', () => {
    expect(sourceKey({ source: 'agent_b' })).toBe('agent_b');
  });

  test('falls back to DEFAULT_SOURCE when source is null', () => {
    expect(sourceKey({ source: null })).toBe(DEFAULT_SOURCE);
  });

  test('initialPresence has a null source, so it keys under DEFAULT_SOURCE', () => {
    expect(sourceKey(initialPresence(1000))).toBe(DEFAULT_SOURCE);
  });

  test('initialPresence renders as away with a "waiting for feed" detail', () => {
    // pre-first-frame placeholder must not visually collide with a real
    // live-idle frame (the operator) -- state=away + explicit reason
    const p = initialPresence(1000);
    expect(p.state).toBe('away');
    expect(p.detail).toBe('waiting for feed');
    expect(p.source).toBeNull();
    expect(p.at).toBe(1000);
  });
});

describe('nextFocusedSource', () => {
  test('returns null when nothing is known', () => {
    expect(nextFocusedSource([], null, 1)).toBeNull();
    expect(nextFocusedSource([], 'agent_a', 1)).toBeNull();
  });

  test('is a no-op wrap with exactly one known source', () => {
    expect(nextFocusedSource(['agent_a'], 'agent_a', 1)).toBe('agent_a');
    expect(nextFocusedSource(['agent_a'], 'agent_a', -1)).toBe('agent_a');
    expect(nextFocusedSource(['agent_a'], null, 1)).toBe('agent_a');
  });

  test('steps forward and wraps at the end', () => {
    const known = ['agent_a', 'agent_b', 'agent_c'];
    expect(nextFocusedSource(known, 'agent_a', 1)).toBe('agent_b');
    expect(nextFocusedSource(known, 'agent_b', 1)).toBe('agent_c');
    expect(nextFocusedSource(known, 'agent_c', 1)).toBe('agent_a');
  });

  test('steps backward and wraps at the start', () => {
    const known = ['agent_a', 'agent_b', 'agent_c'];
    expect(nextFocusedSource(known, 'agent_a', -1)).toBe('agent_c');
    expect(nextFocusedSource(known, 'agent_c', -1)).toBe('agent_b');
  });

  test('starts from the first entry when nothing is focused yet', () => {
    const known = ['agent_a', 'agent_b', 'agent_c'];
    expect(nextFocusedSource(known, null, 1)).toBe('agent_b');
  });

  test('falls back to index 0 when the focused source is no longer known', () => {
    const known = ['agent_b', 'agent_c'];
    expect(nextFocusedSource(known, 'agent_a', 1)).toBe('agent_c');
  });
});
