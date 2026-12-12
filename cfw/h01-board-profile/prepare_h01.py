"""Package an H01 app with the pinned OEM base; never connects to hardware."""
import argparse
import contextlib
import hashlib
import io
import json
from pathlib import Path
import struct
import sys

OEM_NAME = "update_QX7409_BADGE01_H01_V11.1.0.7_20260514.bin"
OEM_SHA256 = "c5c05d654d524364ddb8dcd2fd591f19a0eee8a7e911c648145ed68df8e4c506"
SLOT_SIZE = 1020320


def require(condition, message):
    if not condition:
        raise ValueError(message)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--harness", type=Path, required=True,
                        help="ElectronicCats repo with tools/ufw-repack and jl-misctools")
    parser.add_argument("--app", type=Path, required=True, help="SDK-built H01 app.bin")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    base_path = root / "firmware" / OEM_NAME
    base = base_path.read_bytes()
    require(hashlib.sha256(base).hexdigest() == OEM_SHA256, "OEM base SHA256 mismatch")
    require(not args.output.exists(), "Output already exists; choose a fresh path")
    require(not args.output.with_suffix(".json").exists(), "Manifest already exists")
    app = args.app.read_bytes()
    require(0 < len(app) <= SLOT_SIZE, "App is empty or exceeds the H01 code slot")
    sys.path.insert(0, str(args.harness.resolve() / "tools" / "ufw-repack"))
    from repack_ufw import parse_ufw, repack, crc16_ccitt_false, jl_crc16

    def validate(data, layout):
        inner = data[layout.inner_offset:]
        require(crc16_ccitt_false(inner) == struct.unpack_from("<H", data, 25)[0],
                "Qix CRC mismatch")
        require(jl_crc16(layout.header_plain[2:64]) ==
                struct.unpack_from("<H", layout.header_plain)[0], "UFW header CRC mismatch")
        require(jl_crc16(inner[0x40:0x40 + layout.numents * 0x50]) ==
                struct.unpack_from("<H", layout.header_plain, 2)[0], "UFW list CRC mismatch")
        for entry in layout.entries:
            payload = inner[entry.eoffset:entry.eoffset + entry.esize]
            require(len(payload) == entry.esize, "Truncated UFW entry")
            # Auxiliary OEM entries can carry CRCs in a different representation.
            # They are preserved byte-exactly below; only flash.bin is rewritten.
            if entry.index == layout.flash_entry_idx:
                require(jl_crc16(payload) == entry.edcrc, "UFW flash.bin data CRC")
        for entry in layout.jlfs_top + layout.jlfs_app_dir:
            require(jl_crc16(entry.plain_header[2:]) ==
                    struct.unpack_from("<H", entry.plain_header)[0],
                    "JLFS header CRC: " + entry.name)
            if entry.name in ("app.bin", "app_area_head"):
                payload = layout.flash_bin_plain[
                    entry.data_offset:entry.data_offset + entry.data_size]
                require(len(payload) == entry.data_size, "Truncated JLFS entry")
                require(jl_crc16(payload) == entry.data_crc, "JLFS data CRC: " + entry.name)

    before = parse_ufw(base)
    validate(base, before)
    require(before.chipkey == 0x9847, "Unexpected H01 chipkey")
    require(b"AC707N" in before.header_plain, "Unexpected chip family")
    slot = next(entry for entry in before.jlfs_app_dir if entry.name == "app.bin")
    require(slot.data_size == SLOT_SIZE, "Unexpected H01 code geometry")
    padded = app + b"\xff" * (SLOT_SIZE - len(app))
    # The upstream packer prints diagnostics; keep stdout as a machine-readable manifest.
    with contextlib.redirect_stdout(io.StringIO()):
        require(repack(before, []) == base, "OEM round-trip is not byte-exact")
        output = repack(before, [("app.bin", 0, padded)])
    after = parse_ufw(output)
    validate(output, after)
    require(len(output) == len(base), "Container size changed")
    require(after.chipkey == before.chipkey, "Chipkey changed")
    require(len(after.entries) == len(before.entries) and
            len(after.jlfs_top) == len(before.jlfs_top) and
            len(after.jlfs_app_dir) == len(before.jlfs_app_dir), "Entry count changed")
    for old, new in zip(before.entries, after.entries):
        require((old.name, old.etype, old.eoffset, old.esize) ==
                (new.name, new.etype, new.eoffset, new.esize), "UFW geometry changed")
        if old.index != before.flash_entry_idx:
            start = before.inner_offset + old.eoffset
            require(base[start:start + old.esize] == output[start:start + old.esize],
                    "Non-app UFW payload changed: " + old.name)
    for old, new in zip(before.jlfs_top + before.jlfs_app_dir,
                        after.jlfs_top + after.jlfs_app_dir):
        require((old.name, old.hdr_off, old.data_offset, old.data_size, old.eflags) ==
                (new.name, new.hdr_off, new.data_offset, new.data_size, new.eflags),
                "JLFS geometry changed")
        if old.name not in ("app.bin", "app_area_head") and old.data_crc != 0xffff:
            start, end = old.data_offset, old.data_offset + old.data_size
            require(before.flash_bin_plain[start:end] == after.flash_bin_plain[start:end],
                    "Non-app JLFS payload changed: " + old.name)
    require(after.flash_bin_plain[slot.data_offset:slot.data_offset + SLOT_SIZE] == padded,
            "Packaged app differs from input")
    manifest = {
        "target": "H01/QX7409", "chipkey": "0x9847",
        "oem_sha256": OEM_SHA256, "app_sha256": hashlib.sha256(app).hexdigest(),
        "output_sha256": hashlib.sha256(output).hexdigest(),
        "app_bytes": len(app), "slot_bytes": SLOT_SIZE,
        "headroom_bytes": SLOT_SIZE - len(app), "output_bytes": len(output),
        "oem_uboot_preserved": True, "modified_layer_crc_checks": "passed",
        "hardware_validated": False,
    }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(output)
    args.output.with_suffix(".json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(json.dumps(manifest, indent=2))


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, ImportError, StopIteration) as error:
        sys.exit("H01 packaging refused: " + str(error))
