# R09 Realtek OTA investigation — 2026-09-21

## Result

The nearby R09 reports hardware `RT09_V3.1` and installed firmware
`RT09_3.10.22_260420`. The manufacturer lists Realtek RTL8762 ESF for the R09.
A stock **R09** image has now been retrieved from the vendor, but it is the older
`RT09_3.10.21_251107`. This is an offline analysis base, not an exact backup of
the installed firmware and not a verified recovery image. No OTA commands or
firmware writes were sent to the ring.

## OTA transport evidence

The GATT map captured from the R09 includes the same service and characteristics
used for QRing DFU by Nosh118's working RT02R/RT02CR implementation:

| Role | UUID |
| --- | --- |
| DFU / big-data service | `de5bf728-d711-4e47-af26-65e3012a5dc7` |
| Notify | `de5bf729-d711-4e47-af26-65e3012a5dc7` |
| Write | `de5bf72a-d711-4e47-af26-65e3012a5dc7` |

Upstream frames use a `0xbc` header, command byte, little-endian payload length,
and CRC16/MODBUS. Commands 1–5 start, initialize, transfer, check, and finish an
update. This identifies a plausible transport, **not a live-tested R09 updater**.
The same service also carries ordinary big-data traffic.

Source: [Nosh118 protocol notes at inspected revision](https://github.com/Nosh118/colmi-ring-tools/blob/bf68bf4a0234f8341729fb8d487c34597af088df/docs/protocol.md).

## Reproducible vendor acquisition

[Upstream research](https://github.com/Nosh118/colmi-ring-tools/blob/bf68bf4a0234f8341729fb8d487c34597af088df/docs/research.md)
documents the API base and application-token endpoint. Local testing established
that the returned token is passed in the `token` header. The minimal successful
lookup used `appId=1`, `os=1`, `hardwareVersion=RT09_V3.1`, and
`romVersion=RT09_3.10.00`. No account id or device address was supplied.

- Querying the installed version returned code `60001`, no upgraded version.
- Querying the older baseline returned `RT09_3.10.21_251107`.
- Platform selector 2 and the `/china` endpoint returned that same version.
- Direct `.22` URLs inferred on api1, api2, and the returned China storage host
  returned HTTP 404. This does not prove `.22` is unavailable through every
  rollout channel or the phone app's cache.
- The API returned an HTTP URL; the image was downloaded successfully over HTTPS:
  [vendor stock image](https://api2.qcwxkjvip.com/download/ota/RT09_V3.1/RT09_3.10.21_251107.bin).
- The temporary application token was deleted from local scratch; the reusable
  lookup tool keeps tokens in memory and excludes them from saved results.

## Image evidence

| Field | Observed value |
| --- | --- |
| Size | 137492 bytes |
| SHA-256 | `ac833c69852ccfeae7b4f4ae18b664d26a036f96ecc23e6111f78b88b11c23f2` |
| Outer magic | `0x81bdc3e5` |
| Outer hardware / firmware | `RT09_V3.1` / `RT09_3.10.21_251107` |
| Outer body length | 137412, matching both length fields |
| Outer body byte sum | `0x00c164f1`, matches stored value |
| Nested header / payload offsets | `0x50` / `0x450` |
| Nested payload length | 136388, matches file remainder |
| Control flags / image id | `0x0981` / `0x2793` |
| Execution base / raw git version | `0x00826400` / `0x00001041` |

The candidate SHA field at `0x1c4` is
`f91a0a0f78d5ce020727e517a426376c1036ff627db0ddfedce8534b302b8a54`;
SHA-256 over the payload at `0x450` is
`62e80caaaa22743dbb690d00e252c21ae3f6a218e7266fed9f3ed5b72a9128b1`.
These do not match. The nested CRC16 field is zero. Boot-time integrity policy
and hash coverage remain unresolved; an outer checksum pass is not a complete
integrity or bootability check.

The [Realtek RTL8762E SDK guide](https://www.realmcu.com/img/ipb/en_638358166065142992.pdf)
documents the 1024-byte application header, image control fields, and CRC/SHA
metadata. It is useful for interpreting this container, but does not establish
the ring's OTP configuration, secure-boot policy, or accessible debug pads.

## CFW and recovery implications

Nosh118 demonstrated booting modified **RT02** images by refreshing nested
metadata and marking them ready. The [R12 patch project](https://github.com/DevanMetz/colmi-r12-zwift/tree/2abb1b49c674172a9fb41cec6d5229a8ffb51471)
instead uses an exact stock hash and changes a boot counter and CRC. Both are
useful precedents, not an R09 patch recipe. Do not transplant their code offsets,
identity strings, or boot metadata into this image without R09 analysis.

Recovery through application BLE depends on that application still working.
We have not verified an independent R09 bootloader, SWD access, downgrade
acceptance, or a full flash backup. The downloaded `.21` image must not be labeled
as a proven rollback for the installed `.22` firmware.

Next work:

1. Obtain exact `.22` stock bytes, ideally from Q Ring's cached OTA file or its
   update metadata. An Android cache location observed by other researchers is
   `Android/data/com.app.cq.ring/files/dfu/`; actual phone access remains unchecked.
2. Resolve nested integrity coverage and boot selection against Realtek headers
   and the two R09 firmware versions; locate R09-specific sensor code offline.
3. Establish recovery and an exact-image patch manifest before a first boot
   experiment. Choose the first functional change with the user.

Local binaries, upstream clones, and raw captures are in ignored `scratch/`.
Repository tools perform metadata lookup and offline inspection only. Seven
offline rejection tests pass; live API lookup and inspection of the vendor `.21`
image also pass their declared container checks.

## Integrity-field analysis (2026-09-21, Agent_b continuation)

Independently reproduced on the Agent_b Linux seat: re-ran the vendor lookup (the
installed `.22` still returns retCode 60001 "No upgraded version"; the
`RT09_3.10.00` baseline query still exposes the `.21`), re-downloaded the `.21`
image byte-identical (137492 B, sha256 `ac833c69...b11c23f2`), and re-ran
`firmware.py inspect` (all container checks pass, same field values). The 7
offline tests pass here too.

Then pushed on the open question of what the `0x1c4` SHA field covers, because it
gates whether a safe patch is even possible:

- **The `0x1c4` field is not a plain SHA-256 over any contiguous range.** A search
  of 600+ (start, end) windows, raw and with the field zeroed and with 0/32/64
  byte tail trims, found no range whose SHA-256 equals `f91a0a0f...b302b8a54`. So
  the simplest CFW recipe (edit payload, recompute its SHA, write it back) does
  not apply to this image.
- **No multi-image structure.** The QRing magic `0x81BDC3E5` appears twice (`0x0`
  and `0x84c0`), but the second is coincidental code bytes: parsing `0x84c0` as a
  header yields junk identity strings (`fw=b'1'`) and impossible lengths. The file
  is a single wrapped image whose payload from `0x450` is ARM Thumb code.
- **The `crc16` field (`0x0000`) is not a MODBUS CRC of the payload** (that would
  be `0x48e4`). It is unused/zero in this image.
- **What does verify is the outer body byte-sum** (`0x00c164f1`), the QRing
  transport checksum.

**Implication.** Integrity beyond the outer byte-sum is not reproducible from the
bytes alone. The `0x1c4` field is most likely either a secure-boot
signature/keyed digest (checked by the bootloader against an OTP key, in which
case any OTA modification is rejected without that key) or a build-time hash over
pre-wrapped inputs we do not have. Two branches for the recovery/patch plan, to be
settled before any first boot:
1. If the ROM validates OTA images by the outer byte-sum only, a patched image
   with a corrected sum may be accepted. Test on an expendable unit with a proven
   recovery path first, never the owned ring.
2. If secure boot enforces the `0x1c4` field, OTA CFW is blocked without the
   signing key; a hardware path (SWD/debug pads) would be required, and none is
   confirmed on the R09.

Analysis tool: `tools/colmi/probe_r09_integrity.py` (offline; takes the image
path; re-run against the exact `.22` bytes once obtained). The `.21` bytes are
re-fetchable via `firmware.py lookup --hardware RT09_V3.1 --firmware RT09_3.10.00`
then the returned URL.
