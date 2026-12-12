# Flipper One: fit analysis for the presence arc (2026-10-20; launch update 2026-11-18)

The operator expects to buy a Flipper One when it ships and asked for analysis. His case: it closes many gaps, works as general backhaul, and packs a lot of function per inch on Linux, which would make it a very liquid substrate for LLM agents.

## What it is (as reported)

The Kickstarter launched 2026-11-17. The public base reward is $399; the 1,000-unit $379 Early Bird sold out on day one, and press reports that holders of the $20 pre-order coupon also receive a $379 base tier. This supersedes the $449 reservation price shown in October. The delivery target is July 2027; shipping and local tax are extra. The operator holds a batch #3 coupon.

The launch comparison comes from the durable campaign research in `sseed-config/knowledge/episodic/2026-11-18-flipper-one-kickstarter-details/notes.md`. Kickstarter itself remained behind a Cloudflare bot check, so tier and final-spec facts below are corroborated press reports rather than a direct campaign-page read.

| Field | Reported value |
|---|---|
| SoC | Rockchip RK3576 (4x A72 + 4x A53), Mali-G52, 6 TOPS NPU |
| Memory | 8 GB LPDDR5, 64 GB UFS 2.2, microSD |
| Coprocessor | RP2350/RP2350B running display, buttons, LEDs and power, alive while Linux is off |
| Radios | MediaTek MT7921AUN: Wi-Fi 6E and Bluetooth 5.2. No built-in sub-GHz, NFC, RFID or IR |
| Expansion | One M.2 Key-B slot (PCIe 2.1 x1, USB and SATA3; 2242/3042/3052), external nano-SIM and 20-pin GPIO |
| Wired | 2x Gigabit Ethernet, USB-A 3.1 host, two USB-C (one host/device with DP and PD) |
| Power / size | 24 Wh battery; earlier enclosure figure 155x67x40 mm |
| OS | Debian-based Flipper OS on a mainline kernel, with Collabora working on RK3576 support |

The campaign bundles imply add-on prices of $40 for LoRa, $140 for SDR and $200 for 5G over the $399 base; the all-module bundle is $759 (+$360). Reported standalone prices are $59, $149 and $219 respectively. The 5G option is a Quectel RM520; LoRa uses an SX1262 and supports MeshCore, Meshtastic and Reticulum. The SDR specification is not final.

Still unknown: SSH and package management out of the box (implied by Debian, not stated), bootloader lock, whether Bluetooth can act as central and peripheral or sniff, Wi-Fi monitor mode, simultaneous AP+station behavior, and battery life under the intended BLE/AP/modem workload.

Pre-launch sources: [CNX Software](https://www.cnx-software.com/2026/05/21/flipper-one-a-rockchip-rk3576-powered-portable-arm-linux-computer-and-networking-multi-tool/), [TechCrunch](https://techcrunch.com/2026/05/21/flipper-unveils-a-linux-powered-networking-gadget-built-for-hackers-and-tinkerers/), [official docs portal](https://docs.flipper.net/one/how-to-join), [official product page](https://flipper.net/pages/flipper-one) (metadata only), [IT-Connect](https://www.it-connect.tech/flipper-one-full-specs-and-the-surprising-changes-in-the-flipper-zero-successor/). Launch sources: [CNX Software](https://www.cnx-software.com/2026/11/18/flipper-one-a-rockchip-rk3576-powered-portable-arm-linux-computer-and-networking-multi-tool/), [Hardware Busters](https://hwbusters.com/news/flipper-one-kickstarter-opens-at-399-and-the-hacker-gadget-has-turned-into-a-pocket-linux-router/), and [Pasquale Pillitteri's day-one tier report](https://pasqualepillitteri.it/en/news/34543/flipper-one-launches-on-kickstarter-and-raises-over-8).

## Against our actual gaps

**BLE off Windows.** This is the gap that has cost us most. Every ring and badge session that works runs through the operator's laptop on WinRT, which leaks driver memory on a hung scan (T-4028, nearly bricked the laptop) and needs ssh into a Windows Python setup. the lab VM's passed-through dongle sits too far from the ring for a solid link. A Linux box with a modern Bluetooth radio that a seat can SSH into, and that sits where the operator is, would retire that whole class of trouble: BlueZ plus bleak is the stack every colmi and JieLi tool we have was written against. The MT7921 has mainline Bluetooth support, so central-role use is very likely, though not stated by Flipper. This is a real win, but not one unique to the Flipper One (see below).

**Portable presence and backhaul.** Nothing we own does this. A battery-powered Linux unit with an LTE modem and two Ethernet ports could travel with the operator, keep pulling the ring while he is away from home, and forward to the database container over the private network from anywhere, the way the laptop poller does only when the laptop is open and nearby. It could also be the network bridge for a presence node in a room without good Wi-Fi. This is where his "general backhaul" point holds best.

**Agent substrate.** Debian on mainline means seats can drive it with the same tooling we use on the bench Pi and the lab VM, and the on-board RP2350 is the same chip as our Pico 2 handshaker, so small real-time jobs (GPIO handshakes, LED and display status for the presence surface) could live on the device itself. The open-source posture and the developer portal suggest the platform will be hackable rather than an appliance. The local NPU is a minor bonus for on-device signal processing, not a reason to buy.

**What it does not replace.** The Flipper Zero stays: the One drops sub-GHz, NFC, RFID and IR, so MoniCard NFC work and tag programming still need the Zero. The nRF52840 dongles stay too: nothing says the One can sniff BLE over the air, and the nRF Sniffer is how we would capture vendor-app OTA traffic.

## Verdict

Worth buying if it ships as reported, mainly as the portable, seat-drivable BLE and backhaul node. Launch pricing strengthens the case materially: The operator's reported coupon tier is $379 rather than the earlier $449 reservation price, while the public base is $399. The fully loaded bundle is still a substantial $759, so the case for modules remains portability and battery-backed LTE/SDR/LoRa integration rather than raw component value.

The final campaign spec does not change the architectural fit. RK3576, 8 GB RAM, Linux, dual Ethernet, Bluetooth and the M.2 expansion path remain intact; NFC/RFID/sub-GHz remain absent, so the One still complements rather than replaces the Flipper Zero. July 2027 is a target rather than a guarantee, so no presence dependency should wait on it.

The BLE-off-Windows gap does not need to wait for it. the bench Pi (Pi 3B) already runs Linux on the private network and has onboard Bluetooth 4.1, and a USB Bluetooth 5.x adapter is about $15. Pointing the existing R09 tools at the bench Pi would show now whether a home-based Linux collector beats the laptop poller, and the same scripts would move to the Flipper One unchanged when it arrives.

Check at receipt (or sooner if official documentation answers them): Bluetooth central/peripheral roles under BlueZ, SSH and apt out of the box, bootloader lock, M.2 modem compatibility with the operator's US carrier, simultaneous Wi-Fi AP+station behavior, and battery life with Bluetooth scanning plus backhaul enabled.

## As a system: Flipper One, Flipper Zero and the presence badge

The operator asked how the One fits with the Zero and the incoming Waveshare ESP32-S3-Touch-LCD-1.85B. The three divide cleanly: the badge is the persona's face, voice and ears, the One is the hub that carries the badge's traffic and runs the heavy work, and the Zero is the protocol tool the One can put in an agent's hands.

**The One as the badge's backhaul (G5).** The badge has only 2.4 GHz Wi-Fi and BLE, and design G5 wants it to move between networks without anyone noticing. If the One hosts a 2.4 GHz access point and uplinks over its LTE modem, Ethernet or upstream Wi-Fi, the badge only ever has to know one SSID. The roaming happens on the One, where it is a normal Linux networking problem, instead of in ESP32 firmware. This also squares with G5's "no direct cellular": the badge stays Wi-Fi only and the One holds the modem. Unverified: whether the MT7921 runs AP and station at the same time (LTE uplink sidesteps the question), and battery life with the AP, modem and BLE scanning all on.

**The One as the badge's edge compute (G2, G4).** The design's voice-in plan has two tiers, the ESP32-S3 doing everything or an XVF3800 doing the front end. The One makes a third possible: the badge does AEC, VAD and the G3 store locally, and streams candidate speech over the local link to the One, which runs the G4 "does this qualify" model and even ASR on 8 GB and a 6 TOPS NPU (NPU drivers are not mainline yet, so CPU at first). It also works in reverse for G2: persona voice from the SSEED instance lands on the One and goes to the badge over a one-hop local link, which helps latency. The badge must still work without it, since the One is a nice-to-have carried in a bag, not a dependency.

**The One as the ring's collector.** The R09 pulls move from the Windows laptop to the One (same bleak tools, Linux BlueZ), and the ring's in-range signal plus its temperature and HRV can drive the badge locally: the README's "shift the emote palette when sympathetic tone is high" idea, with no cloud round trip.

**The Zero, made agent-drivable.** The Zero exposes a CLI over USB serial. Plugged into the One's USB host, it becomes something a seat can drive over SSH: NFC reads and emulation for the MoniCard identity-anchor tap, sub-GHz and IR for ambient signals, all without the operator at a desk. Today the Zero is reachable only when the operator runs it by hand. The nRF52840 sniffer dongle could sit on the One's other USB port for the same reason.

**Sequencing.** The badge arrives first, and nothing in its design needs to change: P0-P5 run on home Wi-Fi and the phone hotspot as planned. When the One arrives, it joins as one more known network for the badge plus a host for the ring tools and the Zero. The only design hook worth keeping in mind now is that the badge's transport should treat "server on the local network" and "server over the internet" the same way, so the One can slot in as a nearer server without new firmware.
