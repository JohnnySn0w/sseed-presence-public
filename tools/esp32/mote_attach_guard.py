"""Refuse-before-open guard for attaching to the Mote's serial port (T-7114).

The Mote is a single unit and it is the operator's own carry device, so no
diagnostic attach may reboot it unannounced. Many ESP32-S3 USB-Serial-JTAG
opens toggle DTR/RTS, and the chip resets on some of those transitions, so
every attach path counts as reset-capable until it has been proven otherwise
on the device.

How to use it: call check() BEFORE any open(). If the (os, backend, port)
triple is in VERIFIED_NO_RESET, the attach proceeds. Otherwise it refuses
(AttachRefused, exit code 3) unless the caller passes BOTH reset_ok=True and a
coordination reference (a ticket id such as T-7114, or the operator's go as
operator:tg:<id>). An allowed override is recorded to the log before the port
opens.

VERIFIED_NO_RESET starts empty: no path has been proven yet. An entry is added
only after an on-device proof (open/close N times while the Mote's reboot
counter stays unchanged), in its own reviewed change that names the proof.
"""
from __future__ import annotations

import datetime
import os
import re
import sys

EXIT_REFUSED = 3

# (os_name, backend, port regex): os_name is sys.platform ("win32", "linux").
# Empty on purpose: see the module docstring.
VERIFIED_NO_RESET: tuple[tuple[str, str, str], ...] = ()

COORD_RE = re.compile(r"^(T-\d{3,6}|operator:tg:\d+)$")


class AttachRefused(Exception):
    pass


def is_verified(port: str, backend: str, platform: str | None = None,
                registry=None) -> bool:
    platform = sys.platform if platform is None else platform
    registry = VERIFIED_NO_RESET if registry is None else registry
    for os_name, be, pattern in registry:
        if os_name == platform and be == backend and re.fullmatch(pattern, port, re.I):
            return True
    return False


def check(port: str, backend: str, reset_ok: bool = False, coord: str | None = None,
          platform: str | None = None, registry=None) -> str:
    """Return the attach record line to log, or raise AttachRefused.

    Call this before opening the port; it never opens anything itself."""
    if is_verified(port, backend, platform, registry):
        return f"attach {port} backend={backend} path=verified-no-reset"
    if not reset_ok or not coord:
        raise AttachRefused(
            f"refusing to open {port}: this attach ({backend}) may reset the Mote "
            "(the operator's only unit). Re-run with --reset-ok --coord "
            "<T-NNNN|operator:tg:NNNN> once the reset is coordinated.")
    if not COORD_RE.match(coord):
        raise AttachRefused(
            f"refusing to open {port}: --coord {coord!r} is not a ticket id "
            "(T-NNNN) or the operator's go (operator:tg:NNNN).")
    return f"attach {port} backend={backend} path=reset-capable coord={coord}"


def record(log_path: str, line: str) -> None:
    """Append the attach record before the port opens. Owner-only on creation."""
    stamp = datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="seconds")
    fd = os.open(log_path, os.O_WRONLY | os.O_APPEND | os.O_CREAT, 0o600)
    with os.fdopen(fd, "ab") as f:
        f.write(f"\n### {stamp} {line}\n".encode())


def add_arguments(ap) -> None:
    ap.add_argument("--reset-ok", action="store_true",
                    help="allow an attach that may reset the Mote (needs --coord)")
    ap.add_argument("--coord", help="coordination reference: T-NNNN or operator:tg:NNNN")
