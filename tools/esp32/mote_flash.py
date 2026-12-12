#!/usr/bin/env python3
"""Flash a built Mote image from a package directory (Windows or Linux).

Builds stay on the hypervisor/the build host (tools/esp32 build flow); copy the build directory
(the one holding flash_args, muse-gadget.bin, bootloader/, partition_table/,
srmodels/, ota_data_initial.bin) to this machine, then:

    py mote_flash.py --port COM5 --package C:\\path\\to\\voice-ptt
    python3 mote_flash.py --port /dev/ttyACM0 --package ./voice-ptt

Safety: it refuses unless the connected chip's MAC is the Mote's
(00:00:5E:00:53:f4, override with --mac), every file named in flash_args
exists, and muse-gadget.bin passes `esptool image-info`. It writes exactly
what flash_args lists (NVS, so Wi-Fi credentials, is not touched) and lets
esptool hash-verify the write. --dry-run stops after the checks.
"""
from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path

MOTE_MAC = "00:00:5E:00:53:f4"


def esptool(*args: str) -> subprocess.CompletedProcess:
    cmd = [sys.executable, "-m", "esptool", *args]
    return subprocess.run(cmd, capture_output=True, text=True)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--port", required=True)
    ap.add_argument("--package", required=True, type=Path)
    ap.add_argument("--mac", default=MOTE_MAC)
    ap.add_argument("--dry-run", action="store_true")
    a = ap.parse_args()

    pkg = a.package.resolve()
    flash_args = pkg / "flash_args"
    if not flash_args.is_file():
        print(f"no flash_args in {pkg}")
        return 2
    tokens = flash_args.read_text().split()
    files = [t for t in tokens if not t.startswith("-") and not re.fullmatch(r"0x[0-9a-fA-F]+", t)
             and t not in ("dio", "qio", "80m", "40m", "keep") and not re.fullmatch(r"\d+(MB|m)", t)]
    missing = [f for f in files if not (pkg / f).is_file()]
    if missing:
        print("missing from package:", ", ".join(missing))
        return 2
    info = esptool("--chip", "esp32s3", "image-info", str(pkg / "muse-gadget.bin"))
    if info.returncode != 0:
        print("muse-gadget.bin failed image-info:\n" + info.stdout + info.stderr)
        return 2
    print(f"package ok: {len(files)} files")

    chip = esptool("--chip", "esp32s3", "--port", a.port, "--before", "usb-reset",
                   "--after", "no-reset", "read-mac")
    m = re.search(r"MAC:\s*([0-9a-fA-F:]{17})", chip.stdout)
    if chip.returncode != 0 or not m:
        print("could not read the chip MAC:\n" + chip.stdout + chip.stderr)
        return 3
    if m.group(1).lower() != a.mac.lower():
        print(f"wrong device: MAC {m.group(1)} is not {a.mac}; refusing")
        return 3
    print(f"device ok: {m.group(1)}")
    if a.dry_run:
        print("dry run: not writing")
        return 0

    w = subprocess.run([sys.executable, "-m", "esptool", "--chip", "esp32s3", "--port", a.port,
                        "--before", "usb-reset", "--after", "hard-reset", "write-flash",
                        "@flash_args"], cwd=pkg)
    if w.returncode != 0:
        print("flash failed; the device keeps its previous image only if nothing was written."
              " Re-run, or restore the factory backup (see docs/esp32-buildflow.md).")
        return w.returncode
    print("flashed and verified; the Mote is rebooting")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
