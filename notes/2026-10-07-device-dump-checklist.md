# Device firmware-backup checklist (2026-10-07, agent_b; the operator)

Purpose: no unit gets a write until we hold a recoverable backup of *that unit*. Built from a read-only sweep of sseed-presence, sseed-config (episodic, tickets) and the GPU box/the build host/the lab VM listings. Runbook rule this enforces: `notes/2026-09-21-badge-hacking-runbook.md` (RB) lines 61-63, per-unit whole-chip dump before any CFW.

**Headline: none of the eight units has a full-flash dump of its own.** Every backup we hold is a cloud OTA image or a reference dump from someone else's unit. The two originals flashed without one (BG02, H01) are both unrecoverable today.

| Unit | Backup we hold | Recovery proven? | Before any write |
|---|---|---|---|
| Grey #1, E92 (AC7076, QX7613_V1.3, opened) | Reference only: the GPU box `~/badge-fw-re/jieli-ble-badge-research/firmware/dump_E87.bin` (4 MB, 5a91b18c…), not this unit | No, never flashed (RB:122, 260-266) | [ ] read chipkey (expect 0x9847) [ ] verify panel JG-C132A01 = ST77916 [ ] DP/DM full dump |
| Grey #2 (new, intact, maybe the E87, unconfirmed) | None | No | [ ] read adv name / board stamp [ ] chipkey [ ] full dump |
| Green #1, BG02 (LJ733_MB_V1.5, opened) | None of this unit; generic `oem_DG01.bin` on the GPU box is a V1.1 board | Flashed dg01 CFW 2026-09-22, degraded; now rotating address, no name, unreachable; USB on internal pins (RB:205-243, T-3955) | Treat as bricked; only a BLE boot-window catch |
| Green #2 (new, intact) | None | No | [ ] corrected V1.5 profile (T-3955) [ ] a backup path (no USB pads) |
| Orange #1, H01 (AC7074A7, QX740B_V1.2, chipkey 0x9847, glass cracked) | Cloud OTA `firmware/update_QX7409_BADGE01_H01_V11.1.0.7_20260514.bin` (c5c05d65…) + decrypted app; restore UFW `h01-stock-restore-rcsp.ufw` only on the laptop `scratch/` | Stock->CFW over RCSP worked; CFW->stock restore reported E6=0x00 but did **not** boot; unreachable (`notes/2026-10-02-h01-cfw-progress.md`:20-59) | Wired recovery: DP pad candidate, DM not found. Inventory README line 45 still says "running our CFW", stale |
| Orange #2 (new, intact) | None | No | [ ] keep as stock reference [ ] full dump before any write. CFW flash is on hold until the parts arrive (the operator). When he gives the go: run a bounded scan to confirm #2's MAC (not #1's), then use the laptop kit `scratch/h01-offline-kit`: `qix flash <MAC> firmware/h01-panel-sleep-v8.ufw --oem --probe-only`, then the same command without `--probe-only` (the stock-to-CFW path #1 took). Never use CFW-to-stock restore. |
| MoniCard (SF32LB52x, not opened) | the GPU box `~/monicard-tinker/dumps/` are **a public author's unit, not ours**; `fw_stockrepack.bin` | Stock repack via `mc_ota.py` booted 2026-09-28; patched image accepted but did not run (likely secure boot) | [ ] dump of *this* unit incl. XIP tail + NVDS [ ] locate UART1 pads (T-4215) |
| Colmi R09 (RTL8762E, daily ring) | Stock 3.10.21 cloud image `scratch/RT09_3.10.21_251107.bin` (ac833c69…), also the lab VM `~/firmware/`. Original 3.10.22 never dumped, now overwritten | WinRT DFU flashes 09-26/09-27 succeeded; ring rolled back to stock 3.10.21 on 2026-10-07, so the stock-rollback path is now **tested** (T-3973) | [ ] SWD/pad map (T-3948) [ ] rtltool flash-loader test [ ] SWD dump |

## Cross-cutting gaps (in order)
1. Get JieLi download-mode entry working on the bench; this unblocks DP/DM dumps on the E92 and the three intact duplicates. Entry = the USB_KEY handshake (runbook START HERE). Route: our Pico 2 handshaker, `tools/jl-handshaker/` (built 2026-10-07, untested on hardware), on the operator's Pico 2 plus two 2.2k resistors. JieLi's official Forced Download Tool is a paid hardware dongle doing the same thing, so it's the fallback if ours can't get an ACK.
2. Dump the three intact duplicates first (identity + chipkey + full dump), so each model has a stock reference that is ours.
3. BLE stock-restore on JieLi is disproven as a safety net (E6=0x00 does not mean it boots); do not plan around it.
4. MoniCard and R09 need UART/SWD pad access before a full backup is possible.
5. FT232RL: level jumper is at 3.3 V (moved 2026-10-07); still header the DTR#/RTS# row.
6. Unchecked: the laptop `scratch/` kits may hold more backups.
