export const STATES = ['idle', 'working', 'thinking', 'attention', 'away', 'error'] as const;
export type PresenceStateName = (typeof STATES)[number];

export type Presence = {
  state: PresenceStateName;
  label: string | null;
  detail: string | null;
  source: string | null;
  recent_text: string | null;
  at: number;
};

// label/detail stay short (single-line concepts); recent_text is a
// multi-line activity strip and needs real headroom, well above the
// emitter's own ~900-char cap -- pure safety-net against a misbehaving
// feed, never expected to actually bind in normal operation
const DEFAULT_TEXT_MAX_CHARS = 200;
const RECENT_TEXT_MAX_CHARS = 2000;

export const LOOK: Record<PresenceStateName, { glyph: string; color: string; pulse: boolean }> = {
  idle: { glyph: '◯', color: 'var(--color-muted)', pulse: false },
  working: { glyph: '◉', color: 'var(--color-accent)', pulse: true },
  thinking: { glyph: '◌', color: 'var(--color-experimental)', pulse: true },
  attention: { glyph: '◆', color: 'var(--color-warn)', pulse: true },
  away: { glyph: '◡', color: 'var(--color-dim)', pulse: false },
  error: { glyph: '✕', color: 'var(--color-err)', pulse: false },
};

function text(value: unknown, maxLen: number = DEFAULT_TEXT_MAX_CHARS): string | null {
  return typeof value === 'string' && value.trim() !== '' ? value.trim().slice(0, maxLen) : null;
}

// the feed is untrusted input, so anything that is not a known state is dropped rather than rendered
export function parsePresence(raw: string, now: number): Presence | null {
  let msg: unknown;
  try {
    msg = JSON.parse(raw);
  } catch {
    return null;
  }
  if (typeof msg !== 'object' || msg === null) return null;
  const m = msg as Record<string, unknown>;
  if (typeof m.state !== 'string' || !(STATES as readonly string[]).includes(m.state)) return null;
  return {
    state: m.state as PresenceStateName,
    label: text(m.label),
    detail: text(m.detail),
    source: text(m.source),
    recent_text: text(m.recent_text, RECENT_TEXT_MAX_CHARS),
    at: now,
  };
}

// detail view always shows something, including personas with no activity yet
export function detailText(recentText: string | null): string {
  return recentText ?? 'no recent activity';
}

// pre-first-frame placeholder. Shows on a cold boot before any live frame
// has arrived (state=away + detail names the reason) so a viewer never
// mistakes an unconnected app for a live-idle SSEED. Replaced immediately
// by the first real frame; a subsequent feed-drop keeps the last-known
// live frame rather than reverting here.
export function initialPresence(now: number): Presence {
  return {
    state: 'away',
    label: null,
    detail: 'waiting for feed',
    source: null,
    recent_text: null,
    at: now,
  };
}

// map key for a frame with no source: keeps a null/absent source out of the
// per-source map's key space without ever throwing on it (untrusted input)
export const DEFAULT_SOURCE = 'sseed';

export function sourceKey(p: Pick<Presence, 'source'>): string {
  return p.source ?? DEFAULT_SOURCE;
}

// knob-scroll rotation over whatever sources have actually been observed.
// `known` order is caller-controlled (App.tsx passes Map insertion order,
// which mirrors the emitter's registry order -- see App.tsx for why).
// Rotating with 0 or 1 known sources is a no-op / wraps to the same entry.
export function nextFocusedSource(known: string[], current: string | null, step: 1 | -1): string | null {
  if (known.length === 0) return null;
  const at = current === null ? -1 : known.indexOf(current);
  const from = at === -1 ? 0 : at;
  return known[(from + step + known.length) % known.length];
}
