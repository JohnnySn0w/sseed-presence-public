#!/usr/bin/env python3
"""Nightly Mote capture receiver (T-6396): a resumable LAN file drop.

The Mote uploads closed S#####.RAW files while it is on USB power at night.
Every file is written append-only at an explicit offset, so a dropped Wi-Fi
link resumes where it stopped, and it only becomes a final file once its
sha256 matches the hash the Mote computed from its own SD copy. The Mote
deletes a file from SD only after a 201/200 "complete" answer for it.

Landing layout:

    <root>/<device>/<night>/S#####.RAW         final, sha256-verified
    <root>/<device>/<night>/S#####.RAW.sha256  sidecar written at finalize
    <root>/<device>/<night>/RECORDS.CSV        file,start_utc rows (RTC-valid only)
    <root>/<device>/<night>/NIGHT_COMPLETE     file,bytes,sha256 manifest, written LAST
    <root>/<device>/<night>/.incoming/*.part   in-flight uploads

A night is YYYY-MM-DD, with a -N suffix when that date already has a sealed
night (a second upload session on the same date). NIGHT_COMPLETE seals it.

Protocol (all requests carry "Authorization: Bearer <device token>"):

    POST /v1/<device>/session?date=YYYY-MM-DD
        -> {"night": "<night>"}   the first unsealed night for that date
    GET  /v1/<device>/<night>/<file>
        -> {"received": n, "complete": bool, "sha256": hex|null}
    PUT  /v1/<device>/<night>/<file>?offset=N&total=T&sha256=H
        body = the bytes [N, N+len). offset must equal what is received.
        -> 200 {"received": n, "complete": false}            more to come
        -> 201 {"received": T, "complete": true, "sha256": H} verified + final
        -> 409 offset mismatch / night sealed, 422 hash mismatch (part dropped)
    POST /v1/<device>/<night>/complete
        body = {"files": [names], "records": "file,start_utc\\n..."}
        -> 201 {"sealed": true, "files": n}

Standard library only; runs under systemd (see README.md).
"""
from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import hmac
import json
import os
import re
import shutil
import sys
import threading
from contextlib import contextmanager
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlsplit

DEVICE_RE = re.compile(r"^[a-z0-9][a-z0-9-]{0,31}$")
DATE_RE = re.compile(r"^\d{4}-\d{2}-\d{2}$")
NIGHT_RE = re.compile(r"^(\d{4}-\d{2}-\d{2})(?:-(\d{1,3}))?$")
FILE_RE = re.compile(r"^[SC]\d{5}\.RAW$")
HEX64_RE = re.compile(r"^[0-9a-f]{64}$")

MAX_CHUNK = 16 * 1024 * 1024        # per PUT body
MAX_FILE = 8 * 1024 * 1024 * 1024   # sanity bound on a declared total
MAX_COMPLETE_BODY = 4 * 1024 * 1024
PUT_BODY_TIMEOUT = 30.0
FILE_LOCK_TIMEOUT = 5.0
MIN_FREE_BYTES = 10 * 1024 * 1024 * 1024
MANIFEST = "NIGHT_COMPLETE"
RECORDS = "RECORDS.CSV"


class Reject(Exception):
    def __init__(self, status: int, error: str, **extra):
        super().__init__(error)
        self.status = status
        self.body = {"error": error, **extra}


def load_tokens(path: Path) -> dict[str, str]:
    """`<device> <token>` per line; '#' comments. Returns token -> device."""
    tokens: dict[str, str] = {}
    for raw in path.read_text().splitlines():
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        device, token = line.split()
        if not DEVICE_RE.match(device) or len(token) < 24:
            raise ValueError(f"bad token line for {device!r}")
        tokens[token] = device
    return tokens


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


class Store:
    """Filesystem side, independent of HTTP so it is unit-testable."""

    def __init__(self, root: Path, min_free: int = MIN_FREE_BYTES,
                 file_lock_timeout: float = FILE_LOCK_TIMEOUT):
        self.root = root
        self.min_free = min_free
        self.file_lock_timeout = file_lock_timeout
        self._locks: dict[tuple, threading.Lock] = {}
        self._guard = threading.Lock()

    def lock(self, *key) -> threading.Lock:
        with self._guard:
            return self._locks.setdefault(key, threading.Lock())

    @contextmanager
    def file_lock(self, *key):
        lock = self.lock(*key)
        if not lock.acquire(timeout=self.file_lock_timeout):
            raise Reject(409, "file busy")
        try:
            yield
        finally:
            lock.release()

    def night_dir(self, device: str, night: str) -> Path:
        if not DEVICE_RE.match(device):
            raise Reject(400, "bad device")
        m = NIGHT_RE.match(night)
        if not m:
            raise Reject(400, "bad night")
        try:
            dt.date.fromisoformat(m.group(1))
        except ValueError:
            raise Reject(400, "bad night") from None
        return self.root / device / night

    def sealed(self, device: str, night: str) -> bool:
        return (self.night_dir(device, night) / MANIFEST).exists()

    def session(self, device: str, date: str) -> str:
        if not DATE_RE.match(date):
            raise Reject(400, "bad date")
        with self.lock(device, "session"):
            for n in range(0, 1000):
                night = date if n == 0 else f"{date}-{n + 1}"
                if not self.sealed(device, night):
                    return night
        raise Reject(409, "too many sessions for date")

    def _paths(self, device: str, night: str, name: str) -> tuple[Path, Path, Path]:
        if not FILE_RE.match(name):
            raise Reject(400, "bad file name")
        d = self.night_dir(device, night)
        return d / name, d / ".incoming" / (name + ".part"), d / (name + ".sha256")

    def status(self, device: str, night: str, name: str) -> dict:
        final, part, side = self._paths(device, night, name)
        if final.exists():
            return {"received": final.stat().st_size, "complete": True,
                    "sha256": side.read_text().strip() if side.exists() else None}
        return {"received": part.stat().st_size if part.exists() else 0,
                "complete": False, "sha256": None}

    def put(self, device: str, night: str, name: str, offset: int, total: int,
            sha256: str | None, body, length: int) -> tuple[int, dict]:
        final, part, side = self._paths(device, night, name)
        if not 0 < total <= MAX_FILE or not 0 <= offset <= total:
            raise Reject(400, "bad offset/total")
        if length < 0 or length > MAX_CHUNK or offset + length > total:
            raise Reject(400, "bad length")
        if sha256 is not None and not HEX64_RE.match(sha256):
            raise Reject(400, "bad sha256")
        with self.file_lock(device, night, name):
            if final.exists():
                have = side.read_text().strip() if side.exists() else sha256_file(final)
                if final.stat().st_size == total and (sha256 is None or sha256 == have):
                    try:
                        _drain(body, length)
                    except TimeoutError:
                        raise Reject(408, "body timeout", received=total) from None
                    return 200, {"received": total, "complete": True, "sha256": have}
                raise Reject(409, "final file differs", received=final.stat().st_size)
            if self.sealed(device, night):
                raise Reject(409, "night sealed")
            received = part.stat().st_size if part.exists() else 0
            if offset != received:
                raise Reject(409, "offset mismatch", received=received)
            if length and shutil.disk_usage(self.root).free - length < self.min_free:
                raise Reject(507, "receiver disk low")
            part.parent.mkdir(parents=True, exist_ok=True)
            got = 0
            timed_out = False
            with part.open("ab") as f:
                while got < length:
                    try:
                        block = body.read(min(1 << 16, length - got))
                    except TimeoutError:
                        timed_out = True
                        break
                    if not block:
                        break
                    f.write(block)
                    got += len(block)
                f.flush()
                os.fsync(f.fileno())
            received += got
            if timed_out:
                raise Reject(408, "body timeout", received=received)
            if got != length:
                # A short body (link dropped mid-chunk): keep what landed; the
                # Mote re-asks GET for the offset and resumes from there.
                raise Reject(400, "short body", received=received)
            if received < total:
                return 200, {"received": received, "complete": False}
            if sha256 is None:
                return 200, {"received": received, "complete": False,
                             "error": "sha256 required to finalize"}
            have = sha256_file(part)
            if have != sha256:
                part.unlink()
                raise Reject(422, "sha256 mismatch", received=0, sha256=have)
            side.write_text(have + "\n")
            os.replace(part, final)
            _fsync_dir(final.parent)
            return 201, {"received": total, "complete": True, "sha256": have}

    def complete(self, device: str, night: str, files: list, records: str) -> dict:
        d = self.night_dir(device, night)
        if not isinstance(files, list) or not files or not all(isinstance(f, str) for f in files):
            raise Reject(400, "files must be a non-empty list")
        if not isinstance(records, str):
            raise Reject(400, "records must be a string")
        with self.lock(device, night, "complete"):
            if self.sealed(device, night):
                raise Reject(409, "night sealed")
            rows = []
            for name in sorted(set(files)):
                final, _part, side = self._paths(device, night, name)
                if not final.exists():
                    raise Reject(409, "file not received", file=name)
                digest = side.read_text().strip() if side.exists() else sha256_file(final)
                rows.append(f"{name},{final.stat().st_size},{digest}")
            want = set(files)
            kept = ["file,start_utc"]
            for line in records.splitlines():
                cells = line.strip().split(",")
                if len(cells) == 2 and cells[0] in want:
                    kept.append(f"{cells[0]},{cells[1]}")
            _atomic_write(d / RECORDS, "\n".join(kept) + "\n")
            _atomic_write(d / MANIFEST, "file,bytes,sha256\n" + "\n".join(rows) + "\n")
            return {"sealed": True, "files": len(rows)}


def _drain(body, length: int) -> None:
    left = length
    while left > 0:
        block = body.read(min(1 << 16, left))
        if not block:
            return
        left -= len(block)


def _fsync_dir(path: Path) -> None:
    fd = os.open(path, os.O_RDONLY)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def _atomic_write(path: Path, text: str) -> None:
    tmp = path.with_name(path.name + ".tmp")
    with tmp.open("w") as f:
        f.write(text)
        f.flush()
        os.fsync(f.fileno())
    os.replace(tmp, path)
    _fsync_dir(path.parent)


def make_handler(store: Store, tokens: dict[str, str], body_timeout: float = PUT_BODY_TIMEOUT):
    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"
        server_version = "mote-receiver/1"

        def log_message(self, fmt, *args):
            sys.stderr.write("%s %s\n" % (self.address_string(), fmt % args))

        def _send(self, status: int, body: dict) -> None:
            data = json.dumps(body).encode()
            self.send_response(status)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def _route(self):
            url = urlsplit(self.path)
            parts = [p for p in url.path.split("/") if p]
            if len(parts) < 3 or parts[0] != "v1":
                raise Reject(404, "not found")
            auth = self.headers.get("Authorization", "")
            token = auth[7:] if auth.startswith("Bearer ") else ""
            device = next((dev for tok, dev in tokens.items()
                           if hmac.compare_digest(tok.encode(), token.encode())), None)
            if device is None:
                raise Reject(401, "unauthorized")
            if parts[1] != device:
                raise Reject(403, "token is for another device")
            return parts[1:], {k: v[-1] for k, v in parse_qs(url.query).items()}

        def _length(self) -> int:
            raw = self.headers.get("Content-Length")
            if raw is None or not raw.isdigit():
                raise Reject(411, "content-length required")
            return int(raw)

        def _handle(self, method: str) -> None:
            try:
                parts, q = self._route()
                if method == "GET" and len(parts) == 3:
                    self._send(200, store.status(*parts))
                elif method == "PUT" and len(parts) == 3:
                    try:
                        offset, total = int(q["offset"]), int(q["total"])
                    except (KeyError, ValueError):
                        raise Reject(400, "offset and total required") from None
                    prior_timeout = self.connection.gettimeout()
                    try:
                        self.connection.settimeout(body_timeout)
                        status, body = store.put(*parts, offset, total, q.get("sha256"),
                                                 self.rfile, self._length())
                    finally:
                        self.connection.settimeout(prior_timeout)
                    self._send(status, body)
                elif method == "POST" and len(parts) == 2 and parts[1] == "session":
                    self._send(200, {"night": store.session(parts[0], q.get("date", ""))})
                elif method == "POST" and len(parts) == 3 and parts[2] == "complete":
                    length = self._length()
                    if length > MAX_COMPLETE_BODY:
                        raise Reject(413, "body too large")
                    try:
                        req = json.loads(self.rfile.read(length) or b"{}")
                    except ValueError:
                        raise Reject(400, "bad json") from None
                    self._send(201, store.complete(parts[0], parts[1],
                                                   req.get("files"), req.get("records", "")))
                else:
                    raise Reject(404, "not found")
            except Reject as r:
                if method != "GET":
                    self.close_connection = True   # the body may be unread
                self._send(r.status, r.body)

        def do_GET(self):
            self._handle("GET")

        def do_PUT(self):
            self._handle("PUT")

        def do_POST(self):
            self._handle("POST")

    return Handler


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    ap.add_argument("--root", type=Path, required=True)
    ap.add_argument("--tokens", type=Path, required=True)
    ap.add_argument("--bind", default="0.0.0.0")
    ap.add_argument("--port", type=int, default=8790)
    args = ap.parse_args(argv)
    if not args.root.is_dir():
        print(f"root {args.root} is not a directory", file=sys.stderr)
        return 2
    store = Store(args.root)
    server = ThreadingHTTPServer((args.bind, args.port), make_handler(store, load_tokens(args.tokens)))
    print(f"mote-receiver on {args.bind}:{args.port} -> {args.root}", file=sys.stderr)
    server.serve_forever()
    return 0


if __name__ == "__main__":
    sys.exit(main())
