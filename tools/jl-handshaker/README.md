# jl-handshaker: JieLi USB_KEY dongle on a Pico 2

Puts a JieLi chip (our badges: AC707N/BR35 and AC7074/AC7076) into USB download (UBOOT) mode so `jl-uboot-tool` can dump or reflash it. It does the same job as JieLi's paid "Forced Download Tool" dongle: it bit-bangs the boot ROM's USB_KEY (`0x16EF`, MSB first, about 50 kHz) on D+/D- at power-on, waits for the chip's ACK (both lines held low for 1-2 ms), then lets go of the bus so the PC enumerates the chip. The spec and gotchas are in the START HERE block of `notes/2026-09-21-badge-hacking-runbook.md`.

Build the image from `main.c` with the Raspberry Pi Pico SDK 2.2.0 for the Pico 2 / RP2350 (`jl_handshaker.uf2`; a prebuilt image is not shipped).

## Parts

- Raspberry Pi Pico 2
- 2 resistors, 2.2 k to 4.7 k (2.2 k is best)
- jumper wires, plus access to the badge's D+, D- and GND: the DP/DM pads on the E92, or a USB-C breakout or spliced cable on the H01

## Wiring

```
Pico 2 GP2 ----------------+--------- badge D+  ----- PC USB D+  (green)
Pico 2 GP3 ----------------|--+------ badge D-  ----- PC USB D-  (white)
Pico 2 GP4 --[2.2k]--------+  |
Pico 2 GP4 --[2.2k]-----------+
Pico 2 GND ------------------------- badge GND ----- PC USB GND
```

- The badge's USB goes to the **bench Pi** (`the bench Pi`), not the operator's laptop: on the laptop's USB the badge reboot-loops. Carry VBUS, GND, D+ and D- through; the Pico taps the same D+/D- lines.
- Do **not** connect the Pico's 3V3 or VBUS to the badge. Only GND is shared.
- The chip calibrates its clock from USB bus timing right after the ACK, so keep its bus quiet. The Pi 3B's USB ports and its Ethernet share one internal hub, so **unplug the Pi's Ethernet and run it on Wi-Fi** during a handshake, with nothing else on its USB. If the chip ACKs but never enumerates, add SOF feeding to the firmware (see Design notes).

## Flash the Pico 2 (once)

Hold BOOTSEL, plug the Pico 2 into the laptop, release, and copy the `jl_handshaker.uf2` you built onto the `RP2350` drive. It reboots and starts hunting right away.

## Use

1. Start with the badge **fully off** and its USB unplugged. Power the Pico 2 from the Pi (its serial status then shows on the Pi as `/dev/ttyACM0`).
2. The LED blinks at about 1 Hz while it hunts. A serial monitor on the Pico's COM port shows `hunting, N frames sent`.
3. Plug the badge's USB into the Pi (power-on is when the ROM checks for the key). A battery badge has to be truly off first.
4. On ACK the LED goes **solid**, serial shows `ACK after N frames, last mapping sent: ...`, and the Pi should see a new JieLi device in UBOOT mode (`lsusb`: `4c4a:2942`) instead of `BR35 UDISK` (VID_3654&PID_4B55).
5. Dump it on the Pi, read-only: `cd ~/tools/jl-uboot-tool && ~/tools/venv/bin/python jluboottool.py "read 0x0 0x400000 dump.bin"`. Record the sha256 in the device checklist.
6. To try again, unplug and replug the Pico 2.

LED patterns: about 1 Hz blink = hunting; solid = ACK and bus released; fast double-blink = **wiring check failed**. In that last case the bus reads low with the pullups on, which means the two resistors are missing or a line is shorted. The firmware refuses to hunt in that state, because it would report a false ACK.

## Design notes

- The references disagree on which line is the clock: kagaimiq says D+ is clock and D- is data, while the ElectronicCats scope capture of a real dongle (BR17) has D- as clock and D+ as data. Each frame alternates between the two mappings. The serial output names the mapping in use when the ACK came; record it in the runbook once we have one.
- GP4 drives the pullups only while sensing for the ACK and is high-Z the rest of the time, so once the PC takes over, the resistors put no load on the USB lines.
- Not implemented yet: feeding 1 ms SOF pulses to the chip ourselves after the ACK. That is kagaimiq's mitigation for noisy hubs. A direct port should not need it. If the chip ACKs but never enumerates, add it.
- Build: `PICO_SDK_PATH=/root/pico-sdk cmake -B build && make -C build` (the build host has gcc-arm-none-eabi 12.2 and pico-sdk 2.2.0 at `/root/pico-sdk`).

Sources: kagaimiq `jielie` `isp/usb/usb-key.md`; ElectronicCats `jieli-ble-badge-research/tools/pi-pico-jl-dongle`; kagaimiq `jl-uboot-tool`.
