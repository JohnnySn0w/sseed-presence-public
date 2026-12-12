# H01 teardown and recovery evidence — 2026-10-02

The operator opened the failed-boot H01 after the CFW-to-vanilla native OTA restore.
He reports opening was irreversible; photos show broken housing and cracked
front glass. These are post-restore teardown findings, not evidence of the cause
of the earlier boot failure. The CFW-to-vanilla path is explicitly a no-go until
this unit is recovered and the failure understood. Another H01 is expected next
week; preserve a stock reference rather than repeat this restore experiment.

## Photographic observations

Original images are archived without alteration under
`inventory/ebadge-zrun-h01-30/teardown-2026-10-02/`, photos 1–10.

- Photo 5/8: battery label XW 603040, 3.7 V, 600 mAh, 2.22 Wh, printed 26.04.
  This confirms label capacity; it does not measure remaining charge, battery
  health or a correct firmware voltage-to-percentage curve.
- Photo 5/6: battery leads are soldered to BAT terminals. No removable battery
  plug is visible. Speaker leads go to SPK+/SPK−. Do not confuse the two pairs.
- Photo 7: JieLi chip marking reads AC7074A7; preceding lot text is less clear.
  This is physical chip evidence alongside the established BR35/AC707N SDK family.
- Photo 6/7: touch IC marked AXS 5106L, lower line 2543. Consistent with the
  existing AXS5106L driver work.
- Initial photo reading suggested QX7409_V1.2; the operator's direct inspection on
  October 3 corrects this to **QX740B_V1.2.20251010**. Retain QX7409 as the
  existing OEM firmware/package identifier; it is not the confirmed PCB stamp.
- Photos 9/10: accessible test pads labeled GND, VBAT, 5V, 3V, SDA, SCL,
  TP_INT and TP_RST. Some rotated/small labels are unclear. No USB D+/D−
  pair or UART TX/RX pinout is electrically verified from these photos.
- Photos 2/4: display/touch flex markings include FT-JY018154A-V0 and
  JY018154A-V0-IFPC; remaining flex text is not confidently transcribed.
- Photo 4: front glass is visibly cracked; LCD and digitizer electrical condition
  after teardown are unknown. A blank display is no longer sufficient alone
  to distinguish non-boot from damaged/disconnected display hardware.

## Direct inspection follow-up — 2026-10-03

The operator transcribed the hardware directly:

- MCU: **JL C132749ZFA AC7074A7**.
- Touch controller: **AXS 5106L 2543**. This identifies the touch IC, not the
  LCD display controller; no new LCD-controller identification is established.
- PCB: **QX740B_V1.2.20251010** (supersedes the initial photo reading).
- Front: antenna, SPK and BAT connection points.
- Back: unused MIC connection, an L connection (function uncertain), and
  another unclear connection provisionally transcribed as `mdt?`.
- Test-pad transcription, preserving uncertainties: `JDA`, `GND`, `GND< DP`,
  `SDA`, `SCL`, `TP_RST`, `TP_(?)T`, `GN`, `5V`.

DP is a candidate USB D+ label, not yet a verified electrical connection.
The other USB data pad (DM/D−) is not established. Do not turn the unclear
`mdt?` or `JDA` transcription into a pin assignment. `TP_(?)T` may be TP_INT,
but needs confirmation. The earlier photo readings of VBAT/3V remain provisional
where they differ from direct transcription. No GPIO, UART, USB or power wiring
has been validated by continuity or voltage measurements.

## Recovery constraints and next check

The operator has a Pico 2 (RP2350) and a multimeter, but no GPIO-to-USB-C connection.
The existing ElectronicCats Pico recovery dongle is an RP2040 prototype, not a
verified H01/Pico 2 recovery solution. No boot-key wiring is prescribed yet.

Asked the operator for a DC voltage measurement with USB unplugged: meter leads in
COM/V sockets, black on labeled GND and red on labeled VBAT (photo 10), avoiding
adjacent-pad shorts. No continuity/resistance tests while battery is connected.
Result pending. Battery isolation/desoldering and USB data-pad continuity mapping
have not been performed; no pad shorting or further firmware write authorized
as an established recovery procedure.

## Sources

- User-provided teardown images, archived above.
- [CFW progress and failed restore](2026-10-02-h01-cfw-progress.md).
- [Pico dongle prototype documentation](https://raw.githubusercontent.com/ElectronicCats/jieli-ble-badge-research/main/tools/pi-pico-jl-dongle/README.md).
