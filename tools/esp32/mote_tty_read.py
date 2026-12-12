#!/usr/bin/env python3
"""Bounded Mote console reader for a Linux host without pyserial (the hypervisor).

    python3 mote_tty_read.py /dev/serial/by-id/<mote> '>recstat' 8 \
        --reset-ok --coord T-NNNN

Sends one '>' command (or none, if you pass '') and prints what the Mote
writes for <secs> seconds, then exits. It replaces the old ad-hoc
/tmp/ttycmd.py.

On Linux, a plain open() raises DTR and RTS before anything can clear them,
so this path counts as reset-capable. mote_attach_guard refuses it before the
open unless you pass --reset-ok and a --coord reference (T-7114).
"""
from __future__ import annotations

import argparse
import datetime
import os
import pathlib
import sys
import termios
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import mote_attach_guard as guard  # noqa: E402

BACKEND = "linux-termios"


def raw_115200(fd: int) -> None:
    attrs = termios.tcgetattr(fd)
    attrs[0] = 0                                   # iflag
    attrs[1] = 0                                   # oflag
    attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL  # cflag, no HUPCL
    attrs[3] = 0                                   # lflag
    attrs[4] = attrs[5] = termios.B115200
    attrs[6][termios.VMIN] = 0
    attrs[6][termios.VTIME] = 2
    termios.tcsetattr(fd, termios.TCSANOW, attrs)


def main(argv=None, opener=os.open) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("port")
    ap.add_argument("cmd", help="'>' command to send, or '' to only listen")
    ap.add_argument("secs", type=float)
    ap.add_argument("--log", default=f"mote-{datetime.date.today().isoformat()}.log")
    guard.add_arguments(ap)
    a = ap.parse_args(argv)
    try:
        line = guard.check(a.port, BACKEND, a.reset_ok, a.coord)
    except guard.AttachRefused as e:
        print(f"error: {e}", file=sys.stderr)
        return guard.EXIT_REFUSED
    guard.record(a.log, line)

    fd = opener(a.port, os.O_RDWR | os.O_NOCTTY)
    try:
        raw_115200(fd)
        if a.cmd:
            os.write(fd, b">" + a.cmd.lstrip(">").encode() + b"\r\n")
        deadline = time.monotonic() + a.secs
        while time.monotonic() < deadline:
            chunk = os.read(fd, 4096)
            if chunk:
                sys.stdout.write(chunk.decode("utf-8", "replace"))
        sys.stdout.flush()
    finally:
        os.close(fd)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
