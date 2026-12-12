#!/usr/bin/env python3
"""Offline: find what the R09 image's 0x1c4 SHA-256 field actually covers.

Read-only analysis of the vendor .21 stock image. No network, no BLE, no writes
to any device. Goal: identify the byte range (and any field-zeroing convention)
whose SHA-256 equals the stored field at 0x1c4, to resolve the integrity policy
that any safe patch would have to reproduce.
"""
import hashlib
import struct
import sys
from pathlib import Path

TARGET = "f91a0a0f78d5ce020727e517a426376c1036ff627db0ddfedce8534b302b8a54"
HDR = 0x50          # outer wrapper size
PAYLOAD = 0x450     # nested payload offset
SHA_OFF = 0x1C4     # stored SHA field
SHA_END = 0x1E4


def sha(b):
    return hashlib.sha256(b).hexdigest()


def main():
    data = bytes(Path(sys.argv[1] if len(sys.argv) > 1 else "RT09_3.10.21_251107.bin").read_bytes())
    n = len(data)
    print(f"file len = {n} (0x{n:x}); target = {TARGET}")

    # A "SHA field zeroed" copy: hashes often cover a region that INCLUDES the
    # field, computed with the field zeroed first.
    zeroed = bytearray(data)
    zeroed[SHA_OFF:SHA_END] = b"\0" * 32
    zeroed = bytes(zeroed)

    starts = [0, 0x20, 0x40, HDR, 0x60, 0x6C, 0xB0, 0x100, 0x1E4, 0x200, 0x400, PAYLOAD]
    ends = [n, n - 32, n - 64, n - 128, n - 256, PAYLOAD, SHA_OFF, 0x400, 0x1000]
    tails = [0, 32, 64]  # bytes trimmed from the end

    hits = []
    seen = 0
    for src_name, src in (("raw", data), ("sha-field-zeroed", zeroed)):
        for s in starts:
            for e in ends:
                if e <= s or e > n:
                    continue
                for t in tails:
                    end = e - t
                    if end <= s:
                        continue
                    seen += 1
                    if sha(src[s:end]) == TARGET:
                        hits.append((src_name, s, end))
    print(f"tried {seen} (start,end,variant) combinations")
    if hits:
        for src_name, s, e in hits:
            print(f"  MATCH: {src_name} sha256(data[0x{s:x}:0x{e:x}]) == field@0x1c4  (len {e-s})")
    else:
        print("  no range match for the 0x1c4 field under the tried conventions")

    # CRC16 field at 0x54 is 0x0000 in this image; report what CRC16/MODBUS over
    # the payload would be, so we know whether CRC is disabled or just unfilled.
    def crc16_modbus(b):
        crc = 0xFFFF
        for byte in b:
            crc ^= byte
            for _ in range(8):
                crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
        return crc
    flags, image_id, inner_crc, plen = struct.unpack_from("<HHHI", data, 0x52)
    print(f"nested crc16_field = 0x{inner_crc:04x}; "
          f"crc16/modbus(payload@0x450) = 0x{crc16_modbus(data[PAYLOAD:]):04x}; "
          f"crc16/modbus(nested@0x50) = 0x{crc16_modbus(data[HDR:]):04x}")


if __name__ == "__main__":
    main()
