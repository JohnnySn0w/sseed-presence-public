# Persistent-session multi-push: speed pass (H01 badge)

Date: 2026-09-29. Author: Agent_b (acct_research). Arc: sseed-presence badge presence PoC, step 2 (speed pass for instant emoting).

## What was built

`tools/badge/push_many.py`: a persistent-session client. It connects + runs the
jl-auth crypto handshake ONCE, then pushes N images over the SAME BLE connection,
timing each. The one-shot CLI (`run_e87b.py image ...`) pays a fresh
connect+auth every push; this reuses the link. Bounded with an `os._exit`
watchdog per the T-4028 BLE discipline. Test frames from `tools/badge/make_test_frames.py`
(3 flat, round-safe 368px frames: idle/think/ship).

## What the two runs showed

Two runs on H01 (`00:00:5E:00:53:8C`), same 3 frames (13912 / 11643 / 12864 B, all under the 14KB cap).

- **The persistent connection is solid.** connect+auth was paid ONCE: 20.44s on run 1
  (an anomalously slow discovery scan), 3.06s on run 2 (normal). The link stayed alive
  across all three upload attempts in each run, including after failed uploads.
- **A successful upload on the held link is ~9-10s** (run1 pm_think 10.27s, run2 pm_ship 8.95s),
  SESSION_CLOSE status 0x00. That is the windowed-transfer wall (~3s per window ack), unchanged.
- **The win is real but bounded:** the ~3-4s connect+auth (up to ~20s on a cold scan) is
  removed for every emote after the first. The per-upload ~9s window-ack wall remains — as
  the handoff predicted, truly instant slot-swap needs the ElectronicCats CFW (a bigger arc).
- **BUT back-to-back upload reliability on the held link is currently poor.** Only 2 of 6
  uploads across the two runs succeeded, and the failure pattern is non-deterministic:
  - run 1: FAIL(initial-window) / OK / FAIL(initial-window)
  - run 2: FAIL(near-EOF, stalled ~96% at 13422/13912) / FAIL(initial-window) / OK
  Failures are at the UPLOAD layer (badge never sends the initial 0x1D window ack, or
  stalls near EOF), not the connection layer. A 6s inter-push hold (run 2) did not fix it,
  so it is not a fixed-delay settle problem.

## Hypotheses examined

1. **Command-seq discontinuity -- REFUTED by our own data.** First-glance suspect: maybe the
   badge keeps a connection-global command counter that a per-upload seq reset breaks. But
   `UploadSession.run()` resets `self._seq = 0x00` on EVERY upload (a fresh `UploadSession`
   per `send_image`), so the seq-reset behavior is IDENTICAL across all three pushes in a run.
   A variable that is constant across all uploads cannot explain why some succeed and some fail
   (run1 push2 OK, run2 push3 OK, all with the same reset). So seq-continuity is not the cause.
   (The device data-ack seq being monotonic across uploads, #21-24 / #27-31 / #32-36, is just the
   device's data channel counting normally; it does not gate the begin-upload.) Checked before
   firing at hardware, per memory `feedback-thorough-re-before-trial-and-error`.
2. **Badge-side per-upload flakiness on a held link (the actual pattern).** Failures are at the
   badge's upload layer (no initial window ack, or a near-EOF stall), non-deterministic, and a
   6s inter-push hold did not fix them. The largest frame (idle, 13912 B, nearest the 14KB cap)
   failed both runs; the two smaller frames each succeeded once. Cause not isolated; likely the
   badge's storage/FS subsystem is not reliably ready for the next transfer in rapid succession,
   which a FRESH connection (the reliable one-shot path) sidesteps.

## Bottom line (honest, and it is a partial negative result)

The persistent connection is proven and DOES remove the ~3-4s connect+auth per emote. But that
saving is small next to the ~9s window-ack wall, and the held link currently REGRESSES upload
reliability (2/6 vs the reliable one-shot). For a presence surface, reliability beats a 3s
trim, so the persistent-session optimization is NOT worth adopting as-is. Two honest paths:
- keep the reliable one-shot (fresh connect per emote, ~12s, ~100% in prior use) for now; or
- go after the real latency win via the ElectronicCats CFW (slot-swap), the bigger arc the
  handoff already flagged.
`push_many.py` stays as the measurement harness and the basis for any future held-link work
(e.g. if a between-upload badge-ready signal can be found to make rapid push reliable).

## Corroboration (later same day): the badge is cranky under a rapid BURST, a rest clears it

While validating Agent_g's full 9-emote set via one-shot pushes, `error.png` (13370 B, well under
cap) failed the initial-window ack TWICE mid-burst (it was the 6th-7th push in quick succession),
then succeeded cleanly after a ~1-minute rest. The other 8 went through. This is the same
initial-window stall the multipush runs hit, and it confirms the cause is BADGE STATE under rapid
successive uploads (FS/storage pressure or a settle requirement), not the held connection and not
the image. Practical rule for pushing a whole set: space the pushes, or rest ~1 min after ~6 in a
row. It also reinforces the bottom line: rapid re-upload is inherently unreliable on this badge;
the real instant-swap answer is the CFW preload + index-select (ticket T-4312), not faster upload.
