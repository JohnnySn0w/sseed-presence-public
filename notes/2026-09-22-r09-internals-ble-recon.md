# Colmi R09 internals + BLE recon (firmware-intercept prelim)

Date: 2026-09-22 (overnight, unattended). Owner: Agent_b. Tickets: T-3930 (FW
internals/OTA), T-3928 (radios), T-3927 (temp), T-3929 (data types), under
T-3924. Commissioned by the operator: map the internals,
scope getting the firmware to "reveal its secrets", test data types + BLE
options. All work here is READ-ONLY; no writes or flashing to the ring.

## Live GATT profile (enumerated over BLE, ring MAC 00:00:5E:00:53:02)

    [0x180A] Device Information
       2a27 HW Revision (read)         -> "RT09_V3.1" (via UART channel)
       2a25 Serial Number (read)
       2a26 FW Revision (read)         -> "RT09_3.10.22_260420"
       2a23 System ID (read)          [chip/OUI fingerprint - not yet dumped]
    [6e40fff0-...-24dcca9e]  Nordic-UART-style DATA channel (the colmi protocol)
       6e400002 RX  (write, write-no-resp)
       6e400003 TX  (notify)  + CCCD
    [0x1801] Generic Attribute
       2a05 Service Changed (indicate)
    [0x1812] Human Interface Device (HID)   <- ring also enumerates as a HID
       2a4d Report (r/w/notify, several instances), 2a4b Report Map (read),
       2a4c HID Control Point, 2a33 Boot Mouse Input, 2a4e Protocol Mode,
       2a4a HID Information
    [de5bf728-d711-4e47-af26-65e3012a5dc7]  CUSTOM VENDOR service  <- OTA candidate
       de5bf72a (write, write-no-resp)
       de5bf729 (notify) + CCCD
    [0x1800] Generic Access  (Appearance, PPCP, Device Name, Central Addr Res)
    [0x00001800 Tencent 0xFEE7]  Tencent Holdings service  <- OTA/vendor candidate
       fec9 (read), fea1 (read/notify), fea2 (read/write/indicate)

## Firmware / OTA surface analysis

- Two custom services stand out as the firmware/OTA channels:
  - **de5bf728...** (write + notify) is the classic DFU/OTA shape (a control/data
    write char + a notify char for status). Highest-priority OTA candidate.
  - **Tencent 0xFEE7** (fea1/fea2 read/write/indicate) is the WeChat/Airsync-style
    vendor channel common on Chinese BLE SoCs; some Realtek OTA flows ride here.
- Firmware naming "RT09_*" + the prior teardown note point to a **Realtek** BLE
  SoC (RTL8762-family suspected; exact part pending, see research agent + the
  System ID dump). See `2026-09-21-colmi-r09-realtek-ota.md`.
- The ring also presenting as a **HID** device is notable (gesture/media control
  path) and part of the internals inventory.
- NEXT (read-only): dump System ID (0x2A23) for the chip OUI, read the readable
  vendor chars (fec9/fea1/fea2) to see what they expose, and correlate the
  de5bf728 + 0xFEE7 services against Realtek OTA protocol docs before deciding
  the interception approach. The operator's "undersized recon firmware" idea hinges on
  the OTA image format/size/CRC, which the research pass is chasing.

## BLE radios on the hypervisor (T-3928)

- **Insignia/Dynex BCM20702A0** (19ff:0239, BT4.0, ~2012) = the current reader
  (passed to the lab VM). Weak: ~-66 dBm with the ring 2-3 inches away, line of
  sight. A normal device reads -30 to -45 there, so the dongle radio is the range
  bottleneck (the operator's call, confirmed). Fine at point-blank, drops past ~a foot.
- **nRF52840** (1915:521a) on the HOST, running Nordic "USB CDC BLE Demo" fw
  (enumerates as ttyACM). Repurpose options: nRF-Sniffer (passive BLE capture for
  OTA RE) or Zephyr hci_usb (modern BLE5 HCI central, likely better RX).
  Reflash is reversible but a hardware write; a failed flash needs a physical
  bootloader-button recovery, so do the reflash WITH the operator present, not
  unattended.
- **Intel AX211** (8087:0033) host BT. Usable only host-side or via passthrough
  (reader must stay in the lab VM: BT-in-LXC fails).
- Also present: Espressif USB JTAG/serial (303a:1001).

## Temperature (T-3927)

- cmd 115 (0x73) is the **Device-Notify channel** (ring->client), NOT a temp
  request. Sending it returns a constant status `f3 ee 00...` (0xEE) regardless
  of subdata ([], [0], [1], [5], [5,1], [1,5], [2,5] all tried), and a 30s
  passive listen while charging produced no pushed temp notification.
- Per Gadgetbridge R09 thread (codeberg #4491): temperature requires **enabling
  the on-ring temperature-measurement setting** (a WRITE) and the ring being
  **worn**; temp then accumulates as a log fetched like the HR log. So temp is a
  with-the operator, worn, ring-write task (deferred; held from unattended runs).

## Data types (T-3929)

- Working over stock BLE (read-only), stored to Postgres: battery (100%),
  device-info, realtime HR (<value> bpm), realtime SpO2 (<value>%; leading sample is a
  settle artifact). HR log + steps returned NoData while charging/unworn.
- Untested: HRV (cmd 57), stress/pressure (cmd 55), sleep. CAVEAT: reported
  HR/HRV is low-confidence vs Polar H10 ECG (Tan tip) -> raw PPG is the real goal.

## Connection stability note

The link is marginal enough that rapid connect + `bluetoothctl remove`
(cache-clear) cycles destabilize the ring (it began refusing connections after
many cycles tonight). Lessons: (1) keep the ring close (<= a few inches) for
reliable connects; (2) avoid clearing the BlueZ cache on every run once a stable
bond exists; (3) enumeration (no char reads) survives better than heavy per-char
reads. A stronger radio (nRF/AX211) should widen this margin.
