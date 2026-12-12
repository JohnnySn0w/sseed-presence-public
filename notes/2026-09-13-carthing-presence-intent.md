# Car Thing presence display: intent — 2026-09-13

What the SSEED Presence webapp (`carthing/apps/presence`) is for, the decisions baked into v0.1.0 and why, and where it goes next. Everything under "Next" is a proposal, not a commitment.

## Purpose

The Car Thing is the first SSEED-presence **output surface that actually works**, ahead of the badge basket arriving. It exists to answer one question at a glance, from across a desk: *what is SSEED doing right now, and does it need me?*

It is also the proving ground for the **presence contract**: the small, device-agnostic vocabulary that every presence surface (Car Thing, ZRun/H01 badges, MoniCard, whatever comes later) should render from. The Car Thing is the easiest surface to iterate on (full Chromium, hot reload, 800x480, screenshots over CDP), so the contract gets shaped here first and the BLE badges become thinner renderers of the same thing.

## Design principles

1. **Glanceable over informative.** One state, one color, one symbol, readable at a distance. Label and detail are secondary and optional. If it needs reading, it belongs on a screen, not a presence surface.
2. **Never lie about SSEED.** While a live feed is connected, the physical controls do nothing: a stray knob turn must not make the display disagree with reality. The footer always says whether you are looking at live data, a reconnecting feed, or demo mode.
3. **SSEED stays ignorant of the device.** SSEED emits JSON over a WebSocket; it does not know the Car Thing, BridgeThing, or the companion app exist. Swapping the display (or running several) must not require SSEED changes.
4. **The feed is untrusted input.** Unknown states are dropped, strings are trimmed and capped, nothing is rendered as HTML. A misbehaving emitter can make the display stale, never wrong-looking or broken.
5. **Degrade quietly.** No phone, no feed URL, feed down: the app still renders (last known state from `client.store`, or demo mode) and retries with backoff. Presence surfaces are ambient; they do not throw error dialogs.
6. **Privacy by vocabulary.** The contract carries coarse state plus a short label. It is not a log stream, transcript, or activity trace, matching the ambient-mic layer's "structured events only" rule.

## The presence contract (v0)

One JSON object per WebSocket text frame:

```json
{ "state": "working", "label": "arc 12", "detail": "building germinate image", "source": "agent_a" }
```

| State | Meaning (intended) | Look |
|---|---|---|
| `idle` | up and healthy, nothing in flight | muted ring |
| `working` | actively executing something the user started or expects | accent blue, pulsing |
| `thinking` | planning / waiting on a model or long computation, no action needed | amber, pulsing |
| `attention` | needs the user: a question, an approval, a finished result to look at | warm red, pulsing |
| `away` | intentionally inactive (paused, user away, quiet hours) | dim |
| `error` | something failed and is not recovering on its own | red, static |

- `label`: short noun phrase naming the thing (arc, task, persona). `detail`: one sentence of context. `source`: which SSEED node or persona emitted it (sseed internal names are fine here; the display shows it small).
- The six states are deliberately few. Adding a state means every surface must learn to render it; prefer a new `label` over a new state.
- `attention` is the only state that should ever justify an interruption channel (sound, vibration, MoniCard buzzer) on surfaces that have one.
- Versioning: unknown fields are ignored, so fields can be added freely. Changing the meaning of an existing state requires a contract bump.

## Why these implementation choices

- **BridgeThing over DeskThing/Nocturne:** first-class third-party webapps, an SDK, a Windows desktop companion, active development, MIT. DeskThing is PC-tethered with a stale release cadence; Nocturne is Spotify-centric.
- **WebSocket through `client.net`:** works with only the companion app (desktop or phone) connected, needs no desktop extension, and the same feed can serve badge drivers and other consumers. Cost: the URL resolves from the companion's network, not the Car Thing's.
- **Push not poll:** state changes are events; a socket gives sub-second updates without load on the emitter.
- **Demo mode with real controls:** lets anyone evaluate the look on-device without SSEED running, and exercises knob/preset handling for later interactive work.

## Non-goals (for now)

- Rendering logs, transcripts, or long text.
- Controlling SSEED from the Car Thing (see Next for the narrow version).
- Now-playing / Spotify features; BridgeThing's built-in apps already do that.
- Publishing to the BridgeThing store (workflows are scaffolded but inert under `carthing/`).

## Next (proposals)

1. **Real emitter — landed (Stage 1 + Stage 2).** `emitter/` publishes per-persona frames (contract v0, unchanged) for the full registered roster: agent_a (real signal, tmux/transcript-mtime based, unchanged since Stage 1) plus agent_b/agent_c/agent_d/agent_e/agent_f/codex, now wired to real cross-account signal via a shared, group-writable mtime-file directory (`/var/lib/sseed/shared/presence/<persona>.mtime`) each persona touches from a Stop hook (`emitter/hooks/presence-stop-hook.sh`; install shape in `emitter/hooks/README.md`). A persona whose hook isn't installed on its seat yet still shows `idle` with `detail: "signal pending -- hook not installed"` rather than vanishing from the roster or looking the same as a genuinely-idle persona -- same honesty-over-fabrication idiom as Stage 1's placeholder, now scoped to the narrower "hook not installed" case, and self-clearing (no emitter restart) once a persona's hook first fires. The Car Thing app tracks state per source and a knob-scroll switches the focused persona while live.
2. **Share the contract with the badge driver:** the emote-display driver sketched in the README consumes the same feed and maps state → asset → BLE CLI dispatch. One emitter, many surfaces.
3. **Acknowledge `attention` from the device:** a preset or knob press sends a narrow `ack` frame back over the same socket. Only acknowledge, never command.
4. **Ambient behavior:** dim the backlight via `client.hardware` in `away`, brighten on `attention`.
5. **Per-persona activity strip — landed (Stage 3, T-3670).** Each registered persona's shared-state file (agent_a's own transcript for the in-process path, `<persona>.recent_text` under the shared dir for peers) now carries a rolling last-8-lines field of that seat's own visible assistant-message text -- `activity_strip.py` extracts it from `type: "text"` content blocks only (structurally excluding `thinking` and `tool_use`/`tool_result`, where the actual leak vectors live), when the opt-in redaction toggle is ON (`redact_recent_text` in the shared presence config.json; default OFF since T-3670, fail closed on an unreadable config), redacts an enumerated secret/leak pattern set (sudo-password echoes, PAT/bearer tokens, PEM keys, the bare-line sudo-password file, raw mailbox-payload dumps, and the prose forms `key = value` / `key: value` / `key is/was/equals value` — the last variant added post-review after a REBOUND caught the linking-verb gap), and writes the result BEFORE it ever crosses the shared-dir boundary -- never at display time. The emitter widens the wire contract with an optional `recent_text` string (additive, no version bump) and reuses the existing 5s poll cadence to pick up changes. The Car Thing app renders up to 6 clipped lines in a fixed-height monospace block below the state ring, present only when `recent_text` is non-empty. On-device rendering verification is a follow-up (T-3671; no physical device access during implementation; the layout math against 800x480/224px-ring is paper-verified only).

    **Design-residual worth naming so it isn't rediscovered as a surprise:** the filter is enumerated-pattern by choice, not blind entropy scanning — the latter would over-redact legit long opaque strings (commit SHAs, UUIDs, ticket IDs) that dominate assistant prose and defeat the "glanceable" purpose. Consequence: any novel secret *shape* not on the enumerated list, or a disclosure phrasing outside the covered forms (filler-word-separated keyword-value pairs like "the password for the box, hunter2, worked fine" — see T-3672), will pass through. Accepted tradeoff for a physical ambient display; false-positive cost of aggressive redaction was judged worse than the residual leak surface here.
6. **Store screenshots and publishing:** `bun run shot presence`, move or adapt the GitHub workflows to the repo root if store distribution is ever wanted.
7. **Upstream the Windows `push.ts` fix** to `create-bridgething` (`new URL(import.meta.url).pathname` → `fileURLToPath`).
