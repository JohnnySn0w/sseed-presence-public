# T-4312: displayed-image-by-index is likely a STOCK command, not a CFW build

**2026-09-30, Agent_b.** T-4312 asked to add a CFW BLE attribute that sets the H01's displayed
gallery image to an arbitrary index, on the premise that stock only advances by physical swipe
(the operator) and that this would be a new RCSP command on the JieLi AE01 stack. Reverse
engineering the ZRun app (thorough-RE-before-trial-and-error) found both halves of that premise
need revising, and the capability is very likely already present in stock firmware.

## Two corrections to the T-4312 premise

1. **Wrong stack.** The H01/E92 display is not driven over the JieLi RCSP `AE00/AE01/AE02`
   stack. It uses ZRun's own "QIX" stack over service `C2E6FD00` (write `FD02`, notify `FD01`),
   with no jlauth gate. This is the same finding as `2026-09-29-h01-qix-image-push-protocol.md`.
   A CFW attribute on AE01 would be on a stack this badge does not use for display.

2. **The capability is stock.** The QIX command set (`com/qix/library/command/CommandCode.java`)
   has `SET_PUSH_DIAL = 28` (0x1C). Its handler on both sides carries a 4-byte payload
   `[type, totalDial, isShow, showDial]`:
   - builder: `BTCommandManager.command_a2d_setPushDialInfo` sends
     `sendCommandData(0x1C, [type, totalDial, isShow, showDial])` (line 964-965).
   - parser: `ReceiveCommandParse.pushDialReturnParse` reads the same 4 bytes back
     (`setType/setTotalDial/setIsShow/setShowDial`, line 948).
   - bean: `com/qix/library/bean/MoreDial.java` = {type, totalDial, isShow, showDial}.

   **`showDial` is the index of the stored image to display.** The ZRun UI only ever queries
   this (`command_a2d_getPushDialInfo`, a request-flagged empty 0x1C) and lets the user swipe;
   it never sends a chosen `showDial`. So the firmware very likely supports jump-to-index today,
   and the observed swipe-only behavior is a UI omission, not a firmware limit.

## What this means for T-4312

If the firmware's 0x1C handler re-renders to `showDial` (routes it to the same display path the
swipe handler drives), then the deliverable is a stock client command, no CFW and no flash.
Send `SET_PUSH_DIAL` with `[type, totalDial, isShow=1, showDial=N]` over `FD02`. The only way the
CFW route is still needed is if the handler stores `showDial` as metadata without re-rendering,
in which case the CFW patch would wire `showDial` into the render call. That distinction is a
firmware-RE question (find the 0x1C handler in `badge_trans_task` with the pi32v2 SLEIGH from
T-4414) but the definitive answer is the live test, which is one BLE write.

## Artifact (ready, live run RESERVED)

`tools/badge/qix_set_dial.py` — a minimal QIX client that queries the current dial state and
sets `showDial` to a target index. Frame builder ported verbatim from `BTCommandManager`
(`0x9E` mark, additive checksum, `getFlagStatus` flags/seq) and verified by a no-hardware
self-test:
- SET index=3 (type5,total8,show=1) -> `9e 33 02 1c 04 00 05 08 01 03`
- GET current dial info            -> `9e 9e 82 1c 00 00`

The live run needs `--live` and is RESERVED: The operator at the laptop, the H01 awake, run as a
bounded BLE op (T-4028 discipline: `wait_for` + `async with` + an `os._exit` watchdog, all built
in). No firmware is touched; a wrong `showDial` just shows a different stored image.

## Test plan (the operator-gated, ~2 minutes)

1. Badge awake, phone Bluetooth off, on the laptop: `python3 qix_set_dial.py --live --query`
   to read the current `[type, totalDial, isShow, showDial]` (learn how many slots exist).
2. `python3 qix_set_dial.py --live --index K` for a K within `totalDial`. Watch the screen.
   - Screen jumps to slot K -> T-4312 solved stock, close it, no CFW.
   - No change (state updates but image does not) -> fall back to the CFW route: find the 0x1C
     handler via the SLEIGH and wire `showDial` into the gallery render, then flash.

Grounding: `2026-09-29-h01-qix-image-push-protocol.md`, `2026-09-30-h01-pi32v2-sleigh-install-verify.md`.

---

## LIVE TEST RESULT (2026-09-30, with the operator) — the stock hypothesis is DISPROVEN

Ran the test live (badge up, laptop BT on). The optimistic conclusion above did not hold. What
the live probe established, in order:

- **BIND (0x60) works**, `badge_info` (0xC6) returns screen 360x360 / picture 368x368.
- **The push-dial subsystem is NOT implemented on this badge.** `getPushDialInfo` (0x1C, req on
  FD03) returns nothing at all, no ack, no data. So SET_PUSH_DIAL/showDial is not the mechanism.
- **The badge has no dial/picture slots.** `getPictureSize` (0xDA) returns a mostly-zero payload
  (no slot bitmask), and `getCustomThemeData` (0x1A) returns only a status ack with no
  slot/theme data. qix_push.py's own comment already noted "these badges have NO dial region".
- **SET_THEME (0x19, `[count, dialIndex]`) is accepted** (status 00, no error-08) across indices
  1/2/3/0, but with an empty gallery there is nothing to switch, and the operator saw no change (the
  badge was also in a pairing-mode screen for the first sweep).
- **There are no images on the badge**, and **pushing a still image fails: `0xC5 result: ERROR 08`**
  (the same error-08 qix_probe.py was built to investigate). The badge rejects still-image
  "dial" pushes (fileType 5), consistent with having no dial region.

**Conclusion.** T-4312 as scoped (a swipeable still-image gallery selected by index over a stock
command) does not fit this badge. It is a name-badge (fixed UI pages + emote display), not a
watch with numbered dial slots. The emotes have historically displayed via the **AVI/video path**
(memory `badge-voice-out-avi-works`), not still dials. So "preload a gallery once, jump by index"
needs re-scoping around the AVI display path, and almost certainly needs CFW (there is no stock
index-select for this badge), not the stock command this note first hoped for.

**Process note (own it):** I surfaced "very likely already stock" before the confirming
test. The RE from the decompiled app was correct about the command's existence, but existence in
the shared QIX protocol did not mean the badge firmware implements it. Cheap live test available =
confirm before surfacing a hopeful conclusion, even a hedged one.

**Real blockers, for the methodical follow-up (firmware RE, non-gated):**
1. **error-08 on the image push** — find what condition the 0xC0/0xC5 handler returns 08 for in
   `badge_trans_task` (via the T-4414 pi32v2 SLEIGH). This gates loading ANY image, still or
   otherwise, so it precedes T-4312.
2. **The emote display path** — confirm whether emotes display only via AVI (fileType 12) on this
   badge, and whether a preloaded-and-instant-switch model is even possible without CFW.

