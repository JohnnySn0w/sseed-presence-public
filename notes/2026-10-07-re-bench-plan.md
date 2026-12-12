# RE bench: plan of attack and itemized costs (2026-10-07)

Goal: a real reverse-engineering bench that covers every device arc in this repo (JieLi badges, Colmi R09, MoniCard, future presence boards). The operator should only have to do the physical steps, and an agent seat should be able to drive dumps, debug and captures remotely. It follows the operator's kit policy: build tools from Picos and boards we already own before buying anything.

Hardware records live in the fleet inventory repo, `~/sseed-inventory` (`devices/`, and `wishlist.md` for the kit policy and shopping list). Per-unit backup state is in [2026-10-07-device-dump-checklist.md](2026-10-07-device-dump-checklist.md). JieLi download-mode entry is in the START HERE block of [2026-09-21-badge-hacking-runbook.md](2026-09-21-badge-hacking-runbook.md).

## What we already have

On hand, per sseed-inventory: a **MAX32625PICO** (CMSIS-DAP SWD probe), an **FT232RL** (the rtltool adapter, jumper at 3.3V), an FT234XD UART, an ST-Link V2 clone, a **Raspberry Pi 3B**, one **Pico 2**, a Keysight U1253B DMM, a Nice-Power SPS-C3010 bench PSU, a Flipper Zero, two nRF52840 dongles, and an Insignia 140W GaN charger (enough to drive a Pinecil). Borrowed: a Pinecil and solder kit. Built: `tools/jl-handshaker/` (the JieLi USB_KEY dongle firmware for the Pico 2).

That covers SWD, UART, ROM-UART flashing, power and measurement. What's missing is a logic analyzer, a way to read flash chips directly, a networked host the seats can drive, clean physical connections (breakouts, clips, hooks), and magnification for small pads.

## Plan of attack

**Phase 1: Pi 3B becomes the bench host (done 2026-10-07: `the bench Pi` on the private network, tools in `~/tools`).** Flash Raspberry Pi OS Lite, enable SPI and UART, and install flashrom, OpenOCD, sigrok-cli/PulseView, jl-uboot-tool (the BR35 fork) and rtltool. Joining the private network needs the operator's auth/approval. After that, a seat can SSH in and run dumps, SWD sessions and captures directly instead of going through the operator's laptop. This removes the biggest friction in every arc so far. Badges must be hosted here, not on the operator's laptop: on the laptop's USB the badge reboot-loops. The Pi 3B's USB ports share an internal hub with its Ethernet, and the JieLi boot ROM calibrates its clock from bus timing right after the ACK. So during a handshake run the Pi on Wi-Fi with Ethernet unplugged, and add SOF feeding to the handshaker if the chip ACKs but doesn't enumerate.

**Phase 2: JieLi dumps (the top-priority arc).** Wire the Pico 2 handshaker through the USB-C breakout pair (orange H01 duplicate), or directly to the E92's DP/DM pads. Get the ACK, confirm the chip enumerates as `4c4a:2942` "BR35UBOOT1.00", and dump 4 MB read-only with jl-uboot-tool. Do the intact duplicates first, then the E92, and record each sha256 in the dump checklist. A dump only ever goes back to its own unit, because it carries `key_mac`.

**Phase 3: Logic analyzer.** Flash an original RP2040 Pico with gusmanb's LogicAnalyzer (24 channels, up to 100 MHz, buffered, exports to sigrok/PulseView). Don't use the Pico 2 for this: its author calls the Pico 2 "basically useless" for analysis because of RP2350 GPIO erratum E9. First job: capture the handshaker against a badge, to settle which line is the clock and to see the ACK. Then the MoniCard's 1 Mbaud UART. Put the level-shifter module in front of anything at 1.8V.

**Phase 4: SWD on the ring family.** The MAX32625PICO with OpenOCD (on the Pi or the laptop) against the incoming RTL8762EKF-EVB first, then the R09's pads once they're mapped (T-3948). Goal: a read-only SWD dump, which is the R09 checklist gap.

**Phase 5: Flash chips directly.** The Pi's native SPI plus a SOIC-8 clip runs flashrom (`linux_spi`) on any board that has a separate 8-pin flash chip. This is the generic dump path for new presence hardware.

**Later, when a job needs it:** an own Pinecil (when the borrowed one goes back), hot-air rework for QFN/BGA, and an oscilloscope for signal-integrity work. All deferred.

## Itemized costs

Approximate US retail, not quoted from a store today; check at purchase.

| Item | Qty | Approx. cost | Phase / job |
|---|---|---|---|
| Raspberry Pi Pico (RP2040), with headers (Pico H) | 2 | $10 | logic analyzer + spare |
| Raspberry Pi Pico 2 (RP2350) | 1 | $5 | spare handshaker |
| USB-C breakout, male + female pair (pass-through capable) | 1 pair | $8-12 | badge USB tap (the operator buying) |
| Level-shifter / buffer module (TXU0104 / TXS0108E class), multipack | 1 | $8 | analyzer on 1.8V targets |
| 2.2k resistors (or a small resistor kit) | 1 kit | $5-8 | handshaker pullups |
| SOIC-8 test clip with cable | 1 | $8-15 (Pomona 5250 about $25) | direct flash reads |
| Micro test hooks / grabbers set | 1 | $10-15 | probing small pins |
| Dupont jumper wire set (M-M, M-F, F-F) | 1 | $7 | everything |
| 30 AWG Kynar wire-wrap wire | 1 | $8 | fine pads (E92 DP/DM) |
| USB microscope (or a good loupe) | 1 | $25-40 | small pads, solder checks |
| Flux pen + solder wick, if the borrowed kit lacks them | 1 | $10 | soldering |
| Pin headers for the Pico 2, only if it came bare | 1 strip | $3 | handshaker |
| **Phase 1-5 total** | | **about $100-140** (handshaker alone: items 1-4, about $25-30) | |
| Later: Pinecil (own) | 1 | $26 | when the loaner goes back |
| Later: hot-air rework station | 1 | $60-100 | QFN/BGA work |
| Later: oscilloscope (entry digital) | 1 | $300-400 | signal integrity |

What it replaces: a JieLi Forced Download Tool dongle, a DSLogic or Saleae analyzer ($100-500), a Tigard (about $50), a CH341A/T48 programmer ($10-80) and a J-Link EDU (about $60). The kit policy saves roughly $250-650 against buying the dedicated tools.

## Bench rules

Power boards from the current-limited PSU, not their batteries, while probing. Always share ground. Check each target's I/O voltage before connecting (1.8V parts need the level shifter). Read before write: every unit gets its own dump, recorded in the checklist, before anything is flashed.
