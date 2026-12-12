"""push_many.py -- persistent-session multi-push client for the e87 badge.

Connect + jl-auth ONCE, then push N images over the SAME BLE connection,
timing each. Proves the presence use case: hold one connection open and swap
the displayed emote on a state change, paying connect+auth (the ~3-4s the
one-shot CLI repeats every push) only ONCE.

Bounded + hard-exit watchdog per the T-4028 BLE discipline: a wedged bleak/WinRT
discover() must never orphan this process. Run it under `timeout N ssh ...`.

Usage:
    python push_many.py --address 00:00:5E:00:53:8C [--hold 1.5]
                        [--overall-timeout 110] img1.png img2.png img3.png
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
sys.path.insert(0, r"C:\Users\<user>\r09lib")  # working bleak(+async_timeout), first

from e87_badge.client import E87Client  # noqa: E402

log = logging.getLogger("push_many")


async def _run(address: str, paths: list[str], hold: float) -> list[tuple[str, float, str]]:
    """Connect+auth once, push each path in turn. Returns per-push (path, secs, status)."""
    results: list[tuple[str, float, str]] = []
    connect_t0 = time.monotonic()
    async with E87Client(address) as client:
        connect_dt = time.monotonic() - connect_t0
        print(f"[timing] connect+auth: {connect_dt:.2f}s", flush=True)
        for i, p in enumerate(paths, 1):
            t0 = time.monotonic()
            status = "ok"
            try:
                await client.send_image(p)
            except Exception as exc:  # keep going so one bad frame doesn't kill the run
                status = f"FAIL: {exc}"
            dt = time.monotonic() - t0
            results.append((p, dt, status))
            print(f"[timing] push {i}/{len(paths)} {os.path.basename(p)}: {dt:.2f}s [{status}]", flush=True)
            if hold and i < len(paths):
                await asyncio.sleep(hold)
    print(f"[timing] connect+auth once: {connect_dt:.2f}s", flush=True)
    return results


def _summary(results: list[tuple[str, float, str]]) -> None:
    oks = [dt for _, dt, s in results if s == "ok"]
    print("\n=== push_many summary ===", flush=True)
    for p, dt, s in results:
        print(f"  {os.path.basename(p):24} {dt:6.2f}s  {s}", flush=True)
    if len(oks) >= 2:
        # Steady-state = marginal cost of an extra emote on a held-open session
        # (excludes the very first push, which can carry warmup).
        steady = oks[1:]
        print(f"  steady-state push avg (n={len(steady)}): "
              f"{sum(steady) / len(steady):.2f}s", flush=True)


def main() -> None:
    ap = argparse.ArgumentParser(prog="push_many")
    ap.add_argument("--address", required=True, help="Badge BLE MAC.")
    ap.add_argument("--hold", type=float, default=0.0,
                    help="Seconds to hold each frame before the next push (0 = back to back).")
    ap.add_argument("--overall-timeout", type=float, default=110.0,
                    help="Hard wall-clock budget; process self-kills past it (T-4028).")
    ap.add_argument("paths", nargs="+", help="Image files to push in order.")
    args = ap.parse_args()

    # Hard-exit watchdog: bleak/WinRT can wedge with no exception. Never orphan.
    def _watchdog() -> None:
        time.sleep(args.overall_timeout)
        print("[watchdog] overall timeout exceeded -- hard exit", file=sys.stderr, flush=True)
        os._exit(2)

    threading.Thread(target=_watchdog, daemon=True).start()

    logging.basicConfig(
        level=logging.INFO,
        format="%(asctime)s %(levelname)s %(name)s: %(message)s",
    )

    rc = 0
    try:
        results = asyncio.run(
            asyncio.wait_for(_run(args.address, args.paths, args.hold),
                             timeout=args.overall_timeout - 5)
        )
        _summary(results)
        if any(s != "ok" for _, _, s in results):
            rc = 1
    except Exception as exc:
        print(f"[error] {exc}", file=sys.stderr, flush=True)
        rc = 1
    # os._exit so a lingering bleak/WinRT thread can't hold the process open.
    sys.stdout.flush()
    sys.stderr.flush()
    os._exit(rc)


if __name__ == "__main__":
    main()
