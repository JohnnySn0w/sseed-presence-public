# Car Thing external ecosystem recon — 2026-09-14

Written after the operator flagged that the T-3712 pivot's B4/B1a decision (sseed-config T-3714) was stuck on lacking outside context. Prior state established in `2026-09-14-carthing-mic-pivot-to-native-arecord.md` and `2026-09-14-carthing-mic-bridgething-audio-share-analysis.md` — this note builds on those, not replaces.

## Executive finding

**hw:0,1 is a working single-channel mic on the Superbird hardware — bridgething makes it silent, other firmwares don't.** Under Nocturne firmware (`usenocturne/nocturne`), `carthing-apps`'s voice memo recorder captures cleanly from `hw:0,1` via a documented `/etc/asound.conf` that routes default ALSA capture through `plughw:0,1`. Under bishopdynamics Debian kiosk, BirdThing streams the PDM mic over TCP. Under bridgething, `hw:0,1` is silent (measured ±30 peak against ±32767 full scale). The difference is what the resident daemon does with the second capture link, not the hardware — the superbird SoC has two ALSA capture devices and only one is monopolized. That reveals **path C: switch firmware if the goal is a working single-channel mic without forking bridgething.** For the 4-mic array specifically, hw:0,0 remains locked by whatever daemon runs (nocturned wake-word daemon, bridgething beamformer, or none in a bare Debian) — the array-vs-single-mic decision is orthogonal to the firmware choice.

## Sibling firmware efforts

| Firmware | Repo | hw:0,0 owner | hw:0,1 status | Webapp shape | getUserMedia? |
|---|---|---|---|---|---|
| **Bridgething** | [JoeyEamigh/bridgething](https://github.com/JoeyEamigh/bridgething) (accessed 2026-09-14) | Bridgething daemon (4-ch S32 beamformer + AEC + Opus wire) | Silent — bridgething uses it as some internal reference | `@bridgething/client` SDK; CrKey chromium kiosk | **No** (CrKey stub → NotSupportedError) |
| **Nocturne** | [usenocturne/nocturne](https://github.com/usenocturne/nocturne) (accessed 2026-09-14) | `nocturned` wake-word daemon (single-mic wakeword ONNX) | **Working single-channel mic** | Web-based (nocturne-ui + Vite/React) | **Yes**, via /etc/asound.conf → plughw:0,1 |
| **bishopdynamics Debian kiosk** | [bishopdynamics/superbird-tool](https://github.com/bishopdynamics/superbird-tool) (accessed 2026-09-14); no daemon, just chromium kiosk on Debian | **Free** (no exclusive holder) | Free | Full chromium, arbitrary webapps | **Yes** (unconstrained mic) |
| **DeskThing** | ItsRiprod | Not researched in detail — reports say "no voice support currently"; deferred | — | Vite/React over WS to desktop | Untested |

Load-bearing citation for the Nocturne / carthing-apps finding: `Gilzone/carthing-apps` README (accessed 2026-09-14) — "Because the background Nocturne wake-word daemon (`nocturned`) holds exclusive lock on ALSA device `hw:0,0`, standard `getUserMedia` browser calls failed with `EBUSY (Device or resource busy)`. Discovered that the second capture link (`hw:0,1` on the Superbird sound card) was completely unreserved. Created `/etc/asound.conf` to route default ALSA capture through `plughw:0,1` with automatic resampling." ([source](https://github.com/Gilzone/carthing-apps))

Load-bearing citation for BirdThing under Debian kiosk (accessed 2026-09-14): the project runs "flashed with the bishopdynamics Debian kiosk" and "the Pi feeds that audio into an ALSA loopback (`snd-aloop`) that BirdNET-Pi records and analyzes" — REC_CARD=hw:Loopback,1,0. ([source](https://github.com/nagarajan1295/BirdThing))

## The share-the-mic-with-bridgething path (B1a shape refinement)

**No open issues on bridgething asking for raw-mic-tap or continuous mode** ([source](https://github.com/JoeyEamigh/bridgething/issues), accessed 2026-09-14). Bridgething's exclusive alsa open is a design property, not something the maintainer has publicly acknowledged as a gap.

**ALSA `dsnoop` plugin** ([source](https://alsa.opensrc.org/Dsnoop), accessed 2026-09-14) is the standard way to share a capture stream across processes — "equivalent to dmix but for recording." But it only works when the primary opener opens through dsnoop, not raw hw. Since `crates/core/src/mic/alsa_capture.rs` uses `alsa::PCM::new(device, Direction::Capture, false)` against `hw:0,0` directly, other clients CAN'T dsnoop into that stream. So B1a's minimum-invasive shape is: patch that single line to open via `dsnoop:0,0` (or a named PCM device backed by dsnoop) and then any other arecord/paho pipeline can share. Smaller diff than adding a "continuous capture" mode — no reason logic to touch.

Real caveat: bridgething's DSP takes S32 4-channel. dsnoop can only share identical format across clients (per the ALSA docs). If we dsnoop-share the S32 4-channel stream, downstream consumers get 4-channel S32 which they must handle. That's ideal for the operator's array experimentation but requires the sidecar to know that shape. Not a blocker.

## Reverse-engineered ALSA topology of the Superbird

- Card 0 name: `Superbird` (`axg-sound-card` driver — Amlogic AXG audio family, confirmed on device: `/proc/asound/cards` returns `axg-sound-card - Superbird`).
- Device 0 (`fe.dai-link-0`): the primary mic path, 4-channel S32-capable. Bridgething, nocturned, and every other daemon that reads mic goes here.
- Device 1 (`fe.dai-link-1`): a secondary capture link. **Not an AEC reference channel per se** — TalkTo, the DSP AFE Spotify contracted from DSPG for the Car Thing, uses "interference canceller" tech precisely because "the Car Thing doesn't have the reference signal" ([source](https://www.automotiveinteriorsworld.com/features/exclusive-developing-robust-voice-signals-for-spotifys-car-thing.html), accessed 2026-09-14). So `hw:0,1` isn't a hardware AEC-reference tap. Best current guess: it's a second I2S/PDM link routed through the AXG audio fabric that most firmwares don't populate — Nocturne leaves it alone, and its default state is "the raw far-field mic feed" (either a single element of the array or the pre-beamform sum). Bridgething appears to actively silence it, possibly as an internal AEC stub or a DSP scratch channel. The exact ALSA topology isn't documented in any repo I could find; the axg-sound-card device tree is upstream in the kernel, would need a device-tree readback on-device (`/proc/device-tree/soc/audio-controller@…`) to say more.

## CrKey / Chromecast chromium — patchable?

No community patches found. The CrKey build stubs `getUserMedia` to always throw `NotSupportedError` regardless of secure context (verified via CDP against the operator's running device, `chromium 147.0.0.0 CrKey/1.56.500000`). None of the public Chromecast rooting / patched-CrKey projects (mostly Chromecast v1 audio, Chromecast Ultra) are current with a 147.x branch, and modifying the shipped bridgething chromium would mean rebuilding the whole kiosk image. Not a viable near-term unlock. Any "browser mic" path requires either firmware switch (Nocturne / Debian kiosk full chromium) or capture-out-of-the-browser (native arecord + backhaul, which is what path A already does).

## Multi-channel DSP / mic geometry references

**No public teardown documents the mic geometry.** The `bridgething_dsp::geometry` crate is currently our sharpest source — 4-channel linear array, `ELEMENT_SPACING_M`, `POSITION_TO_CHANNEL = [1, 0, 3, 2]`. Automotive Interiors World's DSPG TalkTo interview (2020) confirms 4 mics + interference-canceller front end but no positions. iFixit's teardown ([source](https://www.ifixit.com/Device/Car_Thing), accessed 2026-09-14) shows the four mic ports at the top of the bezel but doesn't measure spacing. If the operator wants steering/DoA experiments, `bridgething_dsp::geometry` is the ground truth to trust until a native measurement.

## Voice-line integrations found

- **Home Assistant via HA companion webapp on Nocturne** — visual/touch only, no voice.
- **BirdNET-Pi** ([source](https://github.com/nagarajan1295/BirdThing)) — Car Thing PDM mic → TCP → Pi → snd-aloop → BirdNET-Pi. Not Echo/Rhasspy but proves TCP-out-of-Car-Thing pattern works under Debian kiosk. **This is the closest prior art to our path A shape, and it works on Debian kiosk without a daemon problem.**
- **Nocturne+ voice controls** — mentioned as "unlocked" via a paid add-on, no source shown.
- **Rhasspy / Echo / OpenVoiceOS on Car Thing** — no results. Sseed's T-3712 is genuinely new territory.

## Path recalibration for T-3714

| Path | Effort | Preserves | Loses | 4-mic array? |
|---|---|---|---|---|
| **A** (bridgething + hw:0,1 native arecord) | done, silent | kiosk + presence + mic-publisher webapp | | no (silence) |
| **B4** (systemctl stop bridgething → arecord → restart) | small | kiosk between sessions | kiosk during capture | **yes**, 4-ch S32 |
| **B1a** (fork bridgething, patch alsa_capture.rs to open via dsnoop) | small-medium (aarch64 build + binary swap + OTA risk) | kiosk continuously | bridgething OTA path | **yes**, dsnoop-shared 4-ch S32 |
| **C** (switch to Nocturne firmware) | medium (reflash device) | kiosk (Nocturne UI) + working hw:0,1 mic + working getUserMedia | bridgething SDK, our presence + mic-publisher webapp, would need port | **no** (still locked by nocturned) |
| **D** (switch to bishopdynamics Debian kiosk) | medium (reflash) | full chromium + arbitrary webapps + free mic access | everything bridgething-specific | **maybe** (nothing locking hw:0,0, but need to write our own DSP) |

**Recalibrated lean.** If the goal is 4-mic array experimentation specifically, **B4 is still the smallest thing that ships today** — the "kiosk dies while stopped" property is compatible with a "bench mode" workflow. If the goal broadens to "a genuinely-open Car Thing that supports arbitrary voice pipelines," **D (Debian kiosk) has more head-room than B1a** — BirdThing already demonstrates the mic-over-TCP shape end-to-end on that firmware, no fork of anything needed. The operator's "trying new microphone formatings" phrasing reads closer to the D-flavor use case than B4's bench pattern.

## Cross-references

- `sseed-presence/notes/2026-09-14-carthing-mic-pivot-to-native-arecord.md` — pivot arc.
- `sseed-presence/notes/2026-09-14-carthing-mic-bridgething-audio-share-analysis.md` — bridgething internals.
- `sseed-config/tickets/inbox/T-3714.md` — the operator-decision ticket (needs update to reflect Path D as a real option).
