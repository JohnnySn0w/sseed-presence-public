"""push_avi.py -- push a raw AVI (with audio) to the e87 badge over BLE.

Voice-out fallback path: the H01 firmware has avi_play_task + MP3/PCM/ADPCM audio
decoders, so an AVI whose audio track is synthesized speech should play through the
badge speaker when displayed -- no A2DP pairing needed, just the working BLE channel.
Bounded + os._exit watchdog per T-4028.

Usage: python push_avi.py --address <mac> <file.avi>
"""
from __future__ import annotations

import argparse
import asyncio
import logging
import os
import sys
import threading
import time

sys.path.insert(0, r"C:\Users\<user>\e87lib")
sys.path.insert(0, r"C:\Users\<user>\r09lib")

from e87_badge.client import E87Client          # noqa: E402
from e87_badge.const import EXTENSION_ANIMATED   # noqa: E402


async def _run(address: str, path: str) -> None:
    with open(path, "rb") as f:
        data = f.read()
    print(f"[avi] {path}: {len(data)} bytes, extension={EXTENSION_ANIMATED}", flush=True)
    t0 = time.monotonic()
    async with E87Client(address) as client:
        print(f"[avi] connect+auth: {time.monotonic() - t0:.2f}s", flush=True)
        t1 = time.monotonic()
        await client._send_blob(data, extension=EXTENSION_ANIMATED)
        print(f"[avi] upload: {time.monotonic() - t1:.2f}s -- OK", flush=True)


def main() -> None:
    ap = argparse.ArgumentParser(prog="push_avi")
    ap.add_argument("--address", required=True)
    ap.add_argument("--overall-timeout", type=float, default=180.0)
    ap.add_argument("path")
    args = ap.parse_args()

    def _watchdog() -> None:
        time.sleep(args.overall_timeout)
        print("[watchdog] timeout -- hard exit", file=sys.stderr, flush=True)
        os._exit(2)

    threading.Thread(target=_watchdog, daemon=True).start()
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(name)s: %(message)s")

    rc = 0
    try:
        asyncio.run(asyncio.wait_for(_run(args.address, args.path),
                                     timeout=args.overall_timeout - 5))
    except Exception as exc:
        print(f"[error] {exc}", file=sys.stderr, flush=True)
        rc = 1
    sys.stdout.flush()
    sys.stderr.flush()
    os._exit(rc)


if __name__ == "__main__":
    main()
