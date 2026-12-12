// Parsing helpers for echo-tap-bridge WebSocket frames.
//
// The bridge delivers each MQTT event as a JSON frame
// `{topic: "echo/<session>/tap/<kind>", payload: {envelope, data}}`.
// The payload shape follows the ADR-006 envelope + ADR-221 / T-1075 partial
// contract from echo-prismatic, but this display is downstream of an
// untrusted transport, so every accessor treats every field as optional
// and fails open. Extracted from App.tsx for test coverage.

export type TapFrame = {
  topic: string;
  payload: {
    envelope?: unknown;
    data?: unknown;
    // legacy flat shape safety-net -- some older tap emitters landed
    // fields directly on payload rather than nested under data
    [k: string]: unknown;
  };
};

export type TopicKind = 'vad' | 'stt_partial' | 'stt' | 'other';

export type Vad = {
  active: boolean;
  probability: number;
};

/** Parse a raw WS frame. Returns null on anything that isn't a valid
 *  object with a string topic; the caller treats null as a silent no-op. */
export function parseFrame(raw: string): TapFrame | null {
  let msg: unknown;
  try {
    msg = JSON.parse(raw);
  } catch {
    return null;
  }
  if (typeof msg !== 'object' || msg === null) return null;
  const m = msg as { topic?: unknown; payload?: unknown };
  if (typeof m.topic !== 'string') return null;
  const payload =
    typeof m.payload === 'object' && m.payload !== null ? (m.payload as TapFrame['payload']) : {};
  return { topic: m.topic, payload };
}

/** Classify by topic suffix. `echo/<any>/tap/<kind>` -- the session id in
 *  the middle is deliberately not parsed (multi-session displays aren't
 *  currently supported; the display renders whichever session speaks last). */
export function topicKind(topic: string): TopicKind {
  if (topic.endsWith('/tap/vad')) return 'vad';
  if (topic.endsWith('/tap/stt_partial')) return 'stt_partial';
  if (topic.endsWith('/tap/stt')) return 'stt';
  return 'other';
}

/** Read a named field from payload.data.<field> first (envelope shape),
 *  then the flat payload.<field> (legacy shape). Returns undefined when
 *  neither shape carries it. */
export function readField(payload: TapFrame['payload'], field: string): unknown {
  const data = payload.data;
  if (typeof data === 'object' && data !== null) {
    const v = (data as Record<string, unknown>)[field];
    if (v !== undefined) return v;
  }
  return payload[field];
}

/** Extract a VAD reading. Clamps probability to [0,1]; derives active from
 *  the 0.5 threshold when the explicit boolean isn't sent. */
export function readVad(payload: TapFrame['payload']): Vad {
  const active = readField(payload, 'active');
  const probability = readField(payload, 'probability');
  const p = typeof probability === 'number' ? probability : 0;
  const clamped = Math.max(0, Math.min(1, p));
  const a = typeof active === 'boolean' ? active : clamped >= 0.5;
  return { active: a, probability: clamped };
}

/** Extract a text field, trimmed, with optional fallback field name.
 *  Empty strings after trim count as absent -- protects the render from
 *  drawing a partial line that looks like content but is just whitespace. */
export function readText(payload: TapFrame['payload'], primary: string, fallback?: string): string {
  const v = readField(payload, primary);
  if (typeof v === 'string' && v.trim() !== '') return v.trim();
  if (fallback) {
    const w = readField(payload, fallback);
    if (typeof w === 'string' && w.trim() !== '') return w.trim();
  }
  return '';
}
