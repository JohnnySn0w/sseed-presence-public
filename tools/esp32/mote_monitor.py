#!/usr/bin/env python3
"""Watch the Mote's serial log and send it console commands, safely.

    py mote_monitor.py --port COM5                 # Windows
    python3 mote_monitor.py --port /dev/ttyACM0    # Linux

Everything the Mote prints is shown and appended to mote-<date>.log. Type a
line and press Enter to send it as a '>' command (the leading '>' is added).
Shortcuts:
    :gauge          battery log (CSV)           :gauge.reset  clear it
    :sd             microSD info + 1 MiB check  :status       device status
    :mode capture   Mode override (auto|live|capture)
    :quit           exit
One-shot (for scripts/ssh): mote_monitor.py --port COM5 --cmd gauge --for 8

DTR and RTS are held low before open to avoid a reset, but that is NOT
verified on the device, so every attach goes through mote_attach_guard first
(T-7114): it refuses before opening unless the path is verified no-reset or
you pass --reset-ok --coord <T-NNNN|operator:tg:NNNN>. (The 2026-11-23 reboot
The operator heard followed a successful flash; it was not shown to come from an
attach.) Nothing is echoed back. The Mote ignores bare keys and acts only on
'>' lines, so stray bytes can't trigger anything (T-5856).
"""
from __future__ import annotations

import argparse
import datetime
import sys
import threading
import time

import serial
import serial.tools.list_ports

sys.path.insert(0, str(__import__("pathlib").Path(__file__).resolve().parent))
import mote_attach_guard as guard  # noqa: E402

BACKEND = "pyserial-dtr-rts-low"

SHORTCUTS = {"gauge", "gauge.reset", "sd", "status"}


def port_names(names) -> set[str]:
    """Normalize Windows/PowerShell serial names before exact membership tests."""
    return {str(name).strip().casefold() for name in names if str(name).strip()}


def wait_for_port(port: str, want_present: bool, timeout: float, list_names,
                  monotonic=time.monotonic, sleep=time.sleep) -> float:
    """Wait for one bounded USB serial state transition and return elapsed seconds."""
    start = monotonic()
    deadline = start + timeout
    wanted = port.strip().casefold()
    while True:
        present = wanted in port_names(list_names())
        now = monotonic()
        if present == want_present:
            return now - start
        if now >= deadline:
            state = "present" if want_present else "absent"
            raise TimeoutError(f"timed out after {timeout:g}s waiting for {port} to become {state}")
        sleep(min(0.25, deadline - now))


def listed_ports():
    return [item.device for item in serial.tools.list_ports.comports()]


def one_shot(s: "serial.Serial", a) -> int:
    """Remote/scripted use: send, read synchronously until the deadline, exit.

    No reader thread: on Windows, closing a port while another thread sits in
    a blocking read can hang the process, which orphaned two remote monitors
    holding COM3. A watchdog hard-exits regardless (os._exit), so an ssh
    client timeout can never leave this running."""
    import os
    import time
    deadline = time.monotonic() + a.secs + 2.0
    threading.Timer(a.secs + 10.0, lambda: os._exit(3)).start()   # watchdog
    log = open(a.log, "ab", buffering=0)
    s.open()
    for c in a.cmd:
        c = c.lstrip(">")
        s.write(b">" + c.encode() + b"\r\n")
        log.write(f"\n### sent >{c}\n".encode())
    while time.monotonic() < deadline:
        b = s.read(4096)
        if b:
            log.write(b)
            sys.stdout.write(b.decode("utf-8", "replace"))
    sys.stdout.flush()
    log.close()
    os._exit(0)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--port", required=True)
    ap.add_argument("--log", default=f"mote-{datetime.date.today().isoformat()}.log")
    ap.add_argument("--cmd", action="append", default=[],
                    help="one-shot: send this '>' command (repeatable), print output, exit")
    ap.add_argument("--for", dest="secs", type=float, default=8.0,
                    help="one-shot capture length in seconds (default 8)")
    ap.add_argument("--wait-port", choices=("present", "absent", "cycle"),
                    help="wait for COM state only; cycle means unplug then reconnect")
    ap.add_argument("--wait-timeout", type=float, default=120.0,
                    help="bounded COM-state wait in seconds (default 120)")
    guard.add_arguments(ap)
    a = ap.parse_args()

    if a.wait_port:
        try:
            states = (False, True) if a.wait_port == "cycle" else (a.wait_port == "present",)
            for wanted in states:
                elapsed = wait_for_port(a.port, wanted, a.wait_timeout, listed_ports)
                print(f"port {a.port} {'present' if wanted else 'absent'} after {elapsed:.2f}s")
            return 0
        except TimeoutError as e:
            print(f"error: {e}", file=sys.stderr)
            return 2

    try:
        line = guard.check(a.port, BACKEND, a.reset_ok, a.coord)
    except guard.AttachRefused as e:
        print(f"error: {e}", file=sys.stderr)
        return guard.EXIT_REFUSED
    guard.record(a.log, line)

    s = serial.Serial()
    s.port, s.baudrate, s.timeout = a.port, 115200, 0.2
    s.write_timeout = 2
    s.dtr = False
    s.rts = False
    if a.cmd:
        return one_shot(s, a)
    s.open()
    log = open(a.log, "ab", buffering=0)
    stop = threading.Event()

    def reader() -> None:
        while not stop.is_set():
            try:
                b = s.read(4096)
            except serial.SerialException as e:
                print(f"\n[serial lost: {e}]")
                stop.set()
                return
            if b:
                log.write(b)
                sys.stdout.write(b.decode("utf-8", "replace"))
                sys.stdout.flush()

    threading.Thread(target=reader, daemon=True).start()
    print(f"[monitoring {a.port}; logging to {a.log}; :quit to exit]")
    try:
        for line in sys.stdin:
            line = line.strip()
            if stop.is_set():
                break
            if not line:
                continue
            if line == ":quit":
                break
            if line.startswith(":"):
                cmd = line[1:]
                if cmd.startswith("mode "):
                    cmd = "mode=" + cmd.split(None, 1)[1]
                elif cmd not in SHORTCUTS:
                    print(f"[unknown shortcut {line}]")
                    continue
            else:
                cmd = line.lstrip(">")
            s.write(b">" + cmd.encode() + b"\r\n")
            log.write(f"\n### sent >{cmd}\n".encode())
    except KeyboardInterrupt:
        pass
    stop.set()
    s.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
