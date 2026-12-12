# MoniCard stock-BLE tools

Stock-firmware (no-CFW) BLE tooling for the MoniCard SiFli SF32LB52x badge, built
2026-09-29. **MoniCard is PAUSED** (see repo root README priorities) — kept here as a
rich-presence PoC and reference. Protocol confirmed against `bmanturner/monicard-cli`
and on-device (`MoniCard-XXXX`, `00:00:5E:00:53:6E`, fw v2.0.0).

## The program: `mc_swapgui.py` (image-swap latency tester)

Tkinter GUI. Holds one BLE connection open; uploads a chosen/preset 240×320 image to the
badge via the FILE category and reports the transfer time. There is **no jump-to-image**
command in stock firmware, so a "swap" = an upload (a tiny image takes ~3 s, which is why
this is a PoC, not a real-use tool). Also has carousel interval control (0 = freeze).

Runs on the operator's Windows laptop (Python 3.10 at
`C:\Users\<user>\AppData\Local\Programs\Python\Python310`, `bleak` in `C:\Users\<user>\r09lib`).
- Launch: double-click `run_swapgui.cmd` (sets PYTHONPATH, starts `pythonw mc_swapgui.py`).
  **Do not launch a GUI over SSH** — SSH lands in Session 0 and the window won't show / gets
  killed on disconnect; launch from the interactive desktop, or via `schtasks ... /it`.
- Presets (RED/GREEN/BLUE/YELLOW) are pure-Python solid PNGs generated in-memory; "Pick a
  file..." uploads your own image. Close with the window X to release the badge cleanly.

## Supporting BLE tools (all bounded: wait_for + async-with + os._exit watchdog, per T-4028)

| File | What it does |
|---|---|
| `mc_snapshot.py` | Read-only CONTROL state snapshot (version/battery/control-bits/fs/carousel/card status). |
| `mc_readsweep.py` | Raw read sweep of CONTROL opcodes 0–45, logs every notify frame. |
| `mc_read16.py` | READ_CARD_INFO (opcode 16) read-back diagnostic (frame variants, long notify window). |
| `mc_setcard.py` | SET_CARD_INFO writer (opcode 14; `--text`, `--no-datalen`, `--dry-run`). |
| `mc_carousel.py` | SET_CAROUSEL writer (opcode 42; `--value` seconds, 0 = off) + opcode-44 read-back. |
| `mc_upload_test.py` | Headless end-to-end FILE-upload test (the GUI's upload path, verbose). |
| `mc_conntest.py` | Minimal connect/disconnect smoke test. |

## Protocol notes (the load-bearing corrections)
- CONTROL frames = SiFli serial packets: `[1f][00][payload_len:u16le][payload]`. **No inner
  `data_len` field** — the byte after the command word is the sub-op (`01` read / `02` write),
  or, for opcode 14 (card) and 42 (carousel), the value directly.
- Reads use a **single `0x01`** sub-op byte (not `[1,0]`), write-with-response.
- SET_CARD_INFO (14): `[0e 00] + raw UTF-8` (≤319 B). An X link is the native token `X:<handle>`.
  Note: the badge's NFC serves a separate cloud profile, not this text — so BLE card-set does
  not achieve tap-to-link.
- FILE upload (image): two-layer framing, CRC32/MPEG-2 over the 4-byte-aligned file. Sequence
  START(0) → FILE_INFO(13) → FILE_SEND_START(2) → FILE_SEND_DATA(4)×N → FILE_SEND_END(6) → END(8).

Full write-up: `mc_stockpath_findings.md` + `mc_baseline_2026-09-29.md` here, and the sseed-config
episodic note `knowledge/episodic/2026-09-29-monicard-stock-card-write/`.
