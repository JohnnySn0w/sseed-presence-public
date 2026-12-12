# MoniCard stock-BLE card/display session — findings (2026-09-29, agent_b)

Live thread: set own-card to link example.com/profile (no CFW) + prove fast image-swap.
The operator live-directed "freeball it" and confirmed his model: "it's nfc so it's
all text, formatting optional". He also saw images cycling on the badge.

## Protocol correction (verified on device MoniCard-XXXX)
- **CONTROL read sub-opcode is a SINGLE byte `0x01`**, not `bytes([1,0])`. A 2-byte read
  arg makes handlers return a 2-byte status (e.g. CONTROL_INFO -> `02 00`) instead of the
  real payload. BLE_PROTOCOL.md / mc.py's `bytes([1,0])` baseline is wrong for most getters.
- Writes go to the data char `...0002` **with response** (char lacks write-without-response).

## Clean state baseline (arg 0x01) — pre-write
version v2.0.0, serial <serial>, battery 100%, control bits 01010101010100 01,
fs block4096/total2674/free1357, cards_count=1, carousel=2.
READ_CARD_INFO(16) = single status byte, seen fluctuating 0x02 <-> 0x01 (looks DYNAMIC,
not the stored card text). CARD_BY_ID(0) = id0, mac ascii "<device-mac>" (own MAC),
trailing status byte (02/01). Undoc getters 10/12/26/28=0, 30=1.

## SET_CARD_INFO (opcode 14) empirical behavior
- Opcode 14 is IMPLEMENTED (write returns resp cmd=15 data=0x0000, NOT the 0xFFFF
  unsupported sentinel).
- Wrote (all accepted, resp 0x0000, no read-back change):
  - raw UTF-8 "https://example.com/profile" (no sub-opcode)
  - raw "TESTLINK"; and "\x02TESTLINK" (0x02 write sub-opcode prefix) — same 0x0000 resp
- **No BLE read-back reflects the write.** opcode-14-read=0x0000, READ_CARD_INFO(16)=status
  byte only, CARD_BY_ID(38) unchanged. So either (a) opcode 14 persists text that is NOT
  BLE-readable (only shown on display / served over NFC), or (b) opcode 14 is a stub / the
  own-card is cloud-set (api.monicardserv.com) and 14 is a no-op, or (c) format/precondition
  wrong. **mc3.py's "raw UTF-8 string" is the author's UNTESTED assumption (writer skipped).**
- OPEN: decompile RE (mc-re) to confirm what handler 14 does + what 16 returns + cloud-vs-BLE.
- OPEN: ground-truth = the operator checks the badge display / NFC tap for the written text.

## Ask 2 (fast image-swap) — scoping
- No ready image-push tool: mc4/mc5.py enumerate FILE(4) but deliberately EXCLUDE the
  writers (2 FILE_SEND_START / 4 SEND_DATA / 6 SEND_END) to avoid corrupting a transfer.
- mc_ota.py implements OTA (cat 1, has flash-erase, dangerous — not for image push).
- To demo: implement FILE START_REQUEST(0)->SEND_START(2)->DATA(4)->END(6)->END_REQ(8)
  with a small PNG/GIF (FCES container, max_chunk 10240), then SET_CAROUSEL(42) to cycle it.
  Factory assets (boot.gif etc.) are overwrite-protected. Build task, not yet started.

## Safety notes
- Accidentally poked writers 14/34/40/42 with 1-byte reads during the raw sweep; re-read
  confirmed ZERO state change (all values identical) — no harm, writes rejected/no-op.
- All BLE ops bounded (wait_for) + disposed (async-with) + os._exit watchdog (T-4028).
- Tools on laptop C:\Users\<user>\mcota: mc_snapshot.py, mc_readsweep.py, mc_setcard.py
  (PYTHONPATH=C:\Users\<user>\r09lib for bleak).
