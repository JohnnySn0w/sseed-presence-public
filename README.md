# SSEED Presence

[![CI: emitter](https://github.com/JohnnySn0w/sseed-presence-public/actions/workflows/emitter-tests.yml/badge.svg)](https://github.com/JohnnySn0w/sseed-presence-public/actions/workflows/emitter-tests.yml)
[![CI: Muse host](https://github.com/JohnnySn0w/sseed-presence-public/actions/workflows/muse-host-tests.yml/badge.svg)](https://github.com/JohnnySn0w/sseed-presence-public/actions/workflows/muse-host-tests.yml)
[![CI: ESP32 P0](https://github.com/JohnnySn0w/sseed-presence-public/actions/workflows/esp32-p0.yml/badge.svg)](https://github.com/JohnnySn0w/sseed-presence-public/actions/workflows/esp32-p0.yml)
[![Last commit](https://img.shields.io/github/last-commit/JohnnySn0w/sseed-presence-public)](https://github.com/JohnnySn0w/sseed-presence-public/commits/main)
[![License: MIT](https://img.shields.io/github/license/JohnnySn0w/sseed-presence-public)](LICENSE)
![Status: active development](https://img.shields.io/badge/status-active%20development-brightgreen)

SSEED is a system of artificial life: artificed systems that germinate, replicate, adapt and sustain themselves, growing into an ecosystem of cooperating agents that lives in symbiosis with the person it serves. **SSEED Presence** is its optional embodiment layer. It covers the small wearable and desk devices that give the system a physical presence: they let it be seen and heard in a room, and let it sense its surroundings in turn. That means ambient status displays, emote faces, speakers and microphones, and wearables.

This repository is the research and tooling behind that layer. It holds reverse-engineering notes on off-the-shelf devices, firmware overlays for an ESP32-S3 presence node, host-side tools for talking to rings and badges over Bluetooth, a small presence emitter, two audio services, and web apps for the Spotify Car Thing.

## Status

- **Experimental.** Most of this is lab work: protocol captures, feasibility notes, proof-of-concept firmware and bench tools. Several device tracks are paused or kept only as reference. Expect rough edges and hardware-specific assumptions.
- **A snapshot.** This is a single-commit public snapshot of a private working repository. Some material was left out (see [Not included](#not-included)), and some notes still point at it.
- **Firmware images are not included.** The firmware tools work on images you supply yourself: dump your own device, or obtain images through the vendor's own channels.
- Notes are dated lab records. Read them as history; when a note and the code disagree, the code wins.

## How the pieces fit

```
   SSEED agents (elsewhere)              SSEED voice service (separate repo)
            |                              ^       |               |
     activity / state                 speech in  speech out    tap events
            v                           (MQTT)    (MQTT)         (MQTT)
   emitter/ (presence frames)              |       |               v
            |                              |       |      services/echo-tap-bridge
        WebSocket                          |       |               |
            v                              |       |           WebSocket
   carthing/apps/presence                  |       |               v
   (status display)                        |       |      carthing/apps/mic-publisher
                                           |       v
   firmware/muse-185b  (Mote) <------------|-------+
   (face, mics, speaker, SD capture) ----->+
            |                              |
   nightly SD upload (HTTP)                |
            v                              |
   tools/mote (capture receiver)           |
                                           |
   services/echo-mic-relay  ---------------+
   (Car Thing mics, via a relay machine)

   tools/ + notes/ + cfw/   reverse-engineering and drivers for other candidate devices
                            (JieLi display badges, Colmi R09 ring, MoniCard)
   docs/ + presence-node/   design: goals, hardware requirements, a future own-design node
```

- **Presence out.** The emitter publishes each agent's coarse state (idle, working, thinking, and so on) as small JSON frames over a WebSocket. Display surfaces such as the Car Thing presence app render them.
- **Voice in and out.** The Mote (an ESP32-S3 round-display node) and the Car Thing microphones carry speech to SSEED's voice service over MQTT, and the Mote plays replies on its speaker. The voice service itself is not in this repository.
- **Other devices.** Badges, rings and cards were evaluated as cheaper or wearable surfaces. Their notes and tools record what each can and cannot do.

## Repository map

| Path | What it is | Start here |
|---|---|---|
| [`docs/`](docs/) | Presence node design (goals, hardware requirements, firmware architecture), ESP32 build flow, firmware concurrency rules | [`docs/design.md`](docs/design.md) |
| [`firmware/esp32-p0/`](firmware/esp32-p0/) | Minimal ESP-IDF boot and toolchain smoke test for the Mote | `tools/esp32/build.ps1` |
| [`firmware/muse-185b/`](firmware/muse-185b/) | Source overlay that ports Meta's Muse Gadget SDK to the Waveshare ESP32-S3-Touch-LCD-1.85B (the Mote): pixel face, voice path, push-to-talk, SD capture, nightly upload. Includes host-side C unit tests | [`firmware/muse-185b/README.md`](firmware/muse-185b/README.md) |
| [`tools/esp32/`](tools/esp32/) | Pinned-toolchain build scripts, flash, serial monitor and bench tools for the Mote | [`docs/esp32-buildflow.md`](docs/esp32-buildflow.md) |
| [`tools/mote/`](tools/mote/) | Receiver for the Mote's nightly recording upload, plus a retention job | [`tools/mote/README.md`](tools/mote/README.md) |
| [`emitter/`](emitter/) | Python WebSocket server that publishes presence-contract frames | `emitter/__init__.py` |
| [`carthing/`](carthing/) | Bun workspace of Car Thing web apps (`presence`, `mic-publisher`) for the bridgething platform | [`carthing/README.md`](carthing/README.md) |
| [`services/echo-mic-relay/`](services/echo-mic-relay/) | Streams the Car Thing's microphone array to MQTT via a laptop-side relay | [`services/echo-mic-relay/README.md`](services/echo-mic-relay/README.md) |
| [`services/echo-tap-bridge/`](services/echo-tap-bridge/) | Re-publishes voice-service MQTT tap events as WebSocket frames for browser apps | [`services/echo-tap-bridge/README.md`](services/echo-tap-bridge/README.md) |
| [`tools/badge/`](tools/badge/), [`tools/jl-handshaker/`](tools/jl-handshaker/), [`cfw/h01-board-profile/`](cfw/h01-board-profile/) | JieLi display badges: BLE recon and image push, a Pico 2 dongle that enters the chip's USB download mode, and a custom-firmware board profile for the H01 | [`notes/2026-09-21-badge-hacking-runbook.md`](notes/2026-09-21-badge-hacking-runbook.md) |
| [`tools/colmi/`](tools/colmi/), `tools/r09_*.py` | Colmi R09 smart ring: BLE readers, firmware inspection, custom-image build and DFU tooling | [`tools/README.md`](tools/README.md) |
| [`tools/monicard/`](tools/monicard/) | MoniCard badge stock-firmware BLE tools (paused) | [`tools/monicard/README.md`](tools/monicard/README.md) |
| [`tools/voice/`](tools/voice/) | Windows speech-synthesis probes from early badge voice experiments | the scripts |
| `tools/*.py` (other) | PyGhidra helpers used on the R09 ring firmware (function disassembly, SRAM context, trace lookups) | the scripts |
| [`firmware/README.md`](firmware/README.md) | Catalogue of vendor badge OTA packages observed during research (metadata only, no images) | |
| [`presence-node/`](presence-node/) | Draft requirements and software bill of materials for a wearable node of SSEED's own design; nothing built | [`presence-node/README.md`](presence-node/README.md) |
| [`notes/`](notes/) | Dated research notes: device recon, protocol RE, hardware scans, bring-up records, an ESP-IDF issue write-up, a decoded core dump | filenames are dated |

## Building and running

All commands run from the repository root unless noted. Nothing below touches hardware unless it says so.

### Emitter

Python 3.12 (as in CI), with `websockets`.

```sh
python3 -m venv emitter/.venv
emitter/.venv/bin/pip install -r emitter/requirements-test.txt
emitter/.venv/bin/python -m pytest -q emitter/tests     # test suite
emitter/.venv/bin/python -m emitter                     # serve on 0.0.0.0:8787
```

Configuration is by environment variable: `SSEED_EMITTER_HOST`, `SSEED_EMITTER_PORT` (default 8787), `SSEED_PROJECTS_DIR`, `SSEED_SHARED_STATE_DIR`, `SSEED_LOCAL_METRICS_PATH`, `SSEED_LOCAL_TZ` (default UTC) and `SSEED_PRESENCE_CONFIG` (path to the activity-strip redaction toggle). The frame format is defined in `emitter/contract.py` and described in [`notes/2026-09-13-carthing-presence-intent.md`](notes/2026-09-13-carthing-presence-intent.md). An example user unit is in `emitter/systemd/`. The emitter's signal sources are tied to how the private system reports activity, so on another setup expect to adapt `emitter/state_source.py`; when a source cannot be read it reports `idle`.

### Mote firmware (ESP32-S3)

Prerequisites: Docker and PowerShell 7. ESP-IDF 6.0.1 runs from the container image pinned by digest in `tools/esp32/toolchain.json`; outputs land under `scratch/`, which Git ignores.

```powershell
./tools/esp32/build.ps1 doctor        # check Docker and the toolchain image
./tools/esp32/build.ps1 build         # P0 smoke image -> scratch/esp-build/packages/p0
./tools/esp32/build-muse.ps1 -MusePath ../muse-gadget-sdk   # Muse overlay -> scratch/esp-build/muse-185b/package
```

`build-muse.ps1` needs a clone of [facebookincubator/muse-gadget-sdk](https://github.com/facebookincubator/muse-gadget-sdk); it archives the pinned revision `1b894f55`, so your clone must contain that commit. The overlay builds without any Muse service token. Flashing, monitoring and the bench console are covered in [`docs/esp32-buildflow.md`](docs/esp32-buildflow.md) and [`firmware/muse-185b/README.md`](firmware/muse-185b/README.md). `tools/esp32/mote_flash.py` refuses to write unless the attached chip matches the MAC it expects, so run it as `python3 tools/esp32/mote_flash.py --port <serial port> --package <build dir> --mac <your chip's MAC>`, adding `--dry-run` first to run only the checks.

The firmware's host-side unit tests need only a C compiler:

```sh
set -e
mkdir -p scratch/muse-host-tests
for s in firmware/muse-185b/test_*.c; do
  n=$(basename "$s" .c)
  cc -std=c11 -Wall -Wextra -Werror -I firmware/muse-185b "$s" -o "scratch/muse-host-tests/$n" -lm && "scratch/muse-host-tests/$n"
done
python3 tools/esp32/test_mote_attach_guard.py -v
```

### Mote capture receiver

Standard library only. `python3 tools/mote/mote_receiver.py --root <dir> --tokens <file> [--port N]` runs it, and `python3 tools/mote/test_mote_receiver.py` tests it against a local server. It is meant for a trusted private network; see its README for the token file and retention job.

### Car Thing apps

Prerequisites: [Bun](https://bun.sh) (version pinned in `carthing/.bun-version`) and a Car Thing running bridgething.

```sh
cd carthing
bun install --frozen-lockfile
bun run check              # build, bundle and validate the app catalogue
bun run dev presence       # develop against a connected bridgething instance
bun run dev:device presence  # show the dev server on the Car Thing screen
bun run push presence      # build and install to the device
```

The workspace's CI and publish workflows live in `carthing/.github/workflows/`. They run only when `carthing/` is the root of its own repository, as it was originally. See [`carthing/README.md`](carthing/README.md) for adding apps and publishing a catalogue.

### Audio services

- **echo-tap-bridge:** `cd services/echo-tap-bridge`, install `requirements-test.txt` (paho-mqtt, websockets), then run `python3 -m pytest -q test_bridge.py`. `install.sh` installs it as a systemd service on a host with an MQTT broker.
- **echo-mic-relay:** shell scripts for the Car Thing side and a Python listener for the relay machine. The data flow and setup are in its README.

### Badge, ring and card tools

These are Python scripts built on [bleak](https://github.com/hbldh/bleak) (`tools/colmi/requirements.txt`). They need a Bluetooth radio within range of the device, and many write to the device. Read each script's docstring and the matching note before you run it. Offline tests: `cd tools/colmi && python3 -m unittest test_firmware && python3 test_ble_bounded.py`. The JieLi dongle builds from `tools/jl-handshaker/main.c` with the Raspberry Pi Pico SDK; see its README for wiring.

The H01 custom-firmware build (`cfw/h01-board-profile/build-h01.sh`) applies SDK patches that are not part of this snapshot, so it cannot be reproduced from here as-is. Its README and notes document the approach.

## Continuous integration

Workflows in [`.github/workflows/`](.github/workflows/) run on every push:

| Workflow | What it checks |
|---|---|
| `emitter-tests.yml` | Emitter pytest suite on Python 3.12 |
| `muse-host-tests.yml` | Every `firmware/muse-185b/test_*.c` host test, and the Mote attach guard |
| `esp32-p0.yml` | Builds and packages the P0 image and the Muse overlay with the pinned ESP-IDF container, and uploads them as artifacts |

## Not included

Kept out of the snapshot on purpose:

- Vendor firmware images, encrypted or decrypted, and key material. Supply your own.
- Prebuilt binaries, such as the Pico 2 dongle image. Build them from source.
- Vendor manuals and third-party photos.
- SDK patch files derived from vendor SDKs whose licence is not established.
- The device inventory, purchasing records and bill-of-materials pricing.
- A private data pipeline (database, ingest and dashboard) and its autostart wrappers. The ring tools that read a device remain.
- Device usage logs, internal hook scripts that map private accounts, and agent instruction files.
- An internal monitoring job, and a research-environment note that could not be cleaned up to read sensibly.
- Personal and network details. Hostnames, addresses, device identifiers and names in the notes were replaced with generic stand-ins or neutral terms. Where you see `the operator`, `the build host` or documentation-range addresses, substitute your own.

Pointers to excluded files are marked as not included in the public snapshot where they appear.

## Support

Support is optional. If the project is useful to you and you would like to help sustain its ongoing development, you can do so through [Patreon](https://patreon.com/Sn0wgramming) or [Ko-fi](https://ko-fi.com/michaelmahan).

## Licence

MIT; see [`LICENSE`](LICENSE). Third-party components and their licences are listed in [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md), with a machine-readable inventory in [`licences.csv`](licences.csv) and [`licences.json`](licences.json). `firmware/muse-185b/` includes Apache-2.0 code derived from Meta, Waveshare and Espressif sources; see `firmware/muse-185b/LICENSE.waveshare` and the notices file.
