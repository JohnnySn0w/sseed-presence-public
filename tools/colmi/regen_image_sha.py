#!/usr/bin/env python3
"""Regenerate / verify the Colmi R09 QRing image payload-SHA at file offset 0x1c4.

The hash is plain SHA-256 over a DISCONTIGUOUS 3-segment input (it skips the
ctrl header, the 32-byte sha field itself, and a reserved gap). Cracked +
validated byte-exact on RT09_3.10.21_251107.bin; see
notes/2026-09-22-r09-sha-cracked-custom-image-recipe.md. Use --write after
modifying an image payload to make it bootable (then also clear the not_ready
bit @0x52 and rebuild the wrapper body-sum @0x0c). Stdlib only.

Usage:
  regen_image_sha.py img.bin            # verify: computed vs stored
  regen_image_sha.py img.bin --write    # recompute + write into 0x1c4 in place
"""
import argparse, hashlib, struct

H = 0x50  # nested Realtek image-header base


def compute(d):
    payload_len = struct.unpack_from("<I", d, H + 8)[0]        # ctrl_header @0x58
    seg1 = d[H + 12 : H + 12 + 360]                            # 0x5c .. 0x1c4
    seg2 = d[H + 404 : H + 404 + 348]                          # 0x1e4 .. 0x340
    seg3 = d[H + 1008 : H + 1008 + 16 + payload_len]           # 0x440 .. EOF
    return hashlib.sha256(seg1 + seg2 + seg3).digest()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("image")
    ap.add_argument("--write", action="store_true",
                    help="write the recomputed SHA into 0x1c4 in place")
    a = ap.parse_args()
    d = bytearray(open(a.image, "rb").read())
    stored = bytes(d[0x1c4:0x1e4])
    comp = compute(d)
    print("stored  :", stored.hex())
    print("computed:", comp.hex())
    print("match   :", stored == comp)
    if a.write:
        d[0x1c4:0x1e4] = comp
        open(a.image, "wb").write(d)
        print("wrote recomputed SHA into 0x1c4 of", a.image)


if __name__ == "__main__":
    main()
