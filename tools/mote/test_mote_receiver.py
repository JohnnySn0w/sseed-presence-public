#!/usr/bin/env python3
"""Tests for mote_receiver.py and mote_retention.py (T-6396). Stdlib only:
    python3 tools/mote/test_mote_receiver.py
"""
import datetime as dt
import hashlib
import http.client
import json
import os
import socket
import sys
import tempfile
import threading
import time
import unittest
from http.server import ThreadingHTTPServer
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import mote_receiver as mr  # noqa: E402
import mote_retention as ret  # noqa: E402

TOKEN = "t" * 32
OTHER = "o" * 32


class ReceiverTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.store = mr.Store(self.root, min_free=0, file_lock_timeout=0.05)
        handler = mr.make_handler(self.store, {TOKEN: "mote1", OTHER: "mote2"}, body_timeout=0.2)
        self.srv = ThreadingHTTPServer(("127.0.0.1", 0), handler)
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()
        self.port = self.srv.server_address[1]

    def tearDown(self):
        self.srv.shutdown()
        self.srv.server_close()
        self.tmp.cleanup()

    def req(self, method, path, body=b"", token=TOKEN):
        c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=10)
        headers = {"Content-Length": str(len(body))}
        if token:
            headers["Authorization"] = "Bearer " + token
        c.request(method, path, body=body, headers=headers)
        r = c.getresponse()
        out = (r.status, json.loads(r.read() or b"{}"))
        c.close()
        return out

    def upload(self, night, name, data, chunk=1000, sha=None):
        sha = sha or hashlib.sha256(data).hexdigest()
        off, last = 0, None
        while off < len(data):
            part = data[off:off + chunk]
            last = self.req("PUT", f"/v1/mote1/{night}/{name}?offset={off}&total={len(data)}&sha256={sha}", part)
            off += len(part)
        return last

    def test_full_upload_finalizes_with_sidecar(self):
        data = os.urandom(3500)
        status, body = self.upload("2026-11-10", "S00001.RAW", data)
        self.assertEqual(status, 201)
        self.assertTrue(body["complete"])
        d = self.root / "mote1" / "2026-11-10"
        self.assertEqual((d / "S00001.RAW").read_bytes(), data)
        self.assertEqual((d / "S00001.RAW.sha256").read_text().strip(), hashlib.sha256(data).hexdigest())
        self.assertFalse((d / ".incoming" / "S00001.RAW.part").exists())

    def test_resume_from_reported_offset(self):
        data = os.urandom(3000)
        sha = hashlib.sha256(data).hexdigest()
        base = f"/v1/mote1/2026-11-10/S00002.RAW?total=3000&sha256={sha}"
        self.assertEqual(self.req("PUT", base + "&offset=0", data[:1200])[0], 200)
        # a stale retry of an already-landed chunk is refused with the real offset
        status, body = self.req("PUT", base + "&offset=0", data[:1200])
        self.assertEqual((status, body["received"]), (409, 1200))
        self.assertEqual(self.req("GET", "/v1/mote1/2026-11-10/S00002.RAW")[1]["received"], 1200)
        status, body = self.req("PUT", base + "&offset=1200", data[1200:])
        self.assertEqual(status, 201)
        self.assertEqual((self.root / "mote1/2026-11-10/S00002.RAW").read_bytes(), data)

    def test_stalled_put_times_out_releases_lock_and_resumes(self):
        path = "/v1/mote1/2026-11-10/S00042.RAW?offset=0&total=10"
        raw = socket.create_connection(("127.0.0.1", self.port), timeout=2)
        raw.sendall((
            f"PUT {path} HTTP/1.1\r\n"
            f"Host: 127.0.0.1:{self.port}\r\n"
            f"Authorization: Bearer {TOKEN}\r\n"
            "Content-Length: 10\r\n"
            "Connection: close\r\n\r\nabc"
        ).encode())
        part = self.root / "mote1/2026-11-10/.incoming/S00042.RAW.part"
        for _ in range(50):
            if part.exists():
                break
            time.sleep(0.005)
        self.assertTrue(part.exists())
        self.assertEqual(self.req("PUT", path, b"abcdefghij")[0], 409)

        response = b""
        while True:
            block = raw.recv(4096)
            if not block:
                break
            response += block
        raw.close()
        self.assertIn(b" 408 ", response.split(b"\r\n", 1)[0])
        self.assertEqual(part.read_bytes(), b"")

        status, body = self.req("PUT", path, b"abcdefghij")
        self.assertEqual((status, body["received"]), (200, 10))

    def test_put_timeout_is_scoped_to_body_read_on_keepalive(self):
        c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=2)
        headers = {"Authorization": "Bearer " + TOKEN, "Content-Length": "3"}
        c.request("PUT", "/v1/mote1/2026-11-10/S00043.RAW?offset=0&total=6", b"abc", headers)
        first = c.getresponse()
        self.assertEqual(first.status, 200)
        first.read()
        time.sleep(0.3)
        c.request("GET", "/v1/mote1/2026-11-10/S00043.RAW", headers={"Authorization": "Bearer " + TOKEN})
        response = c.getresponse()
        self.assertEqual((response.status, json.loads(response.read())["received"]), (200, 3))
        c.close()

    def test_stalled_idempotent_final_put_returns_408_without_changing_final(self):
        data = b"abcdefghij"
        sha = hashlib.sha256(data).hexdigest()
        path = f"/v1/mote1/2026-11-10/S00044.RAW?offset=0&total=10&sha256={sha}"
        self.assertEqual(self.req("PUT", path, data)[0], 201)
        final = self.root / "mote1/2026-11-10/S00044.RAW"

        raw = socket.create_connection(("127.0.0.1", self.port), timeout=2)
        raw.sendall((
            f"PUT {path} HTTP/1.1\r\n"
            f"Host: 127.0.0.1:{self.port}\r\n"
            f"Authorization: Bearer {TOKEN}\r\n"
            "Content-Length: 10\r\n"
            "Connection: close\r\n\r\nabc"
        ).encode())
        response = b""
        while True:
            block = raw.recv(4096)
            if not block:
                break
            response += block
        raw.close()
        self.assertIn(b" 408 ", response.split(b"\r\n", 1)[0])
        self.assertEqual(final.read_bytes(), data)

    def test_hash_mismatch_drops_part_and_never_finalizes(self):
        data = os.urandom(2000)
        status, body = self.upload("2026-11-10", "S00003.RAW", data, sha="0" * 64)
        self.assertEqual(status, 422)
        self.assertEqual(body["received"], 0)
        st = self.req("GET", "/v1/mote1/2026-11-10/S00003.RAW")[1]
        self.assertEqual((st["received"], st["complete"]), (0, False))

    def test_final_put_without_sha_does_not_finalize(self):
        status, body = self.req("PUT", "/v1/mote1/2026-11-10/S00004.RAW?offset=0&total=10", b"x" * 10)
        self.assertEqual(status, 200)
        self.assertFalse(body["complete"])
        self.assertFalse((self.root / "mote1/2026-11-10/S00004.RAW").exists())

    def test_full_part_zero_byte_finalize_then_seal_before_next_night(self):
        first = self.root / "mote1/2026-11-12"
        first.mkdir(parents=True)
        (first / "NIGHT_COMPLETE").write_text("file,bytes,sha256\n")
        data = b"old partial night" * 97
        sha = hashlib.sha256(data).hexdigest()
        base = f"/v1/mote1/2026-11-12-2/S00006.RAW?total={len(data)}"
        status, body = self.req("PUT", base + "&offset=0", data)
        self.assertEqual((status, body["received"], body["complete"]),
                         (200, len(data), False))
        status, body = self.req(
            "PUT", base + f"&offset={len(data)}&sha256={sha}", b"")
        self.assertEqual((status, body["received"], body["complete"]),
                         (201, len(data), True))
        status, body = self.req(
            "POST", "/v1/mote1/2026-11-12-2/complete",
            json.dumps({"files": ["S00006.RAW"], "records": ""}).encode())
        self.assertEqual((status, body["sealed"]), (201, True))
        self.assertTrue((self.root / "mote1/2026-11-12-2/NIGHT_COMPLETE").exists())
        self.assertEqual(
            self.req("POST", "/v1/mote1/session?date=2026-11-12")[1]["night"],
            "2026-11-12-3")

    def test_reupload_of_final_file_is_idempotent(self):
        data = os.urandom(1500)
        self.upload("2026-11-10", "S00005.RAW", data)
        status, body = self.upload("2026-11-10", "S00005.RAW", data, chunk=1500)
        self.assertEqual((status, body["complete"]), (200, True))
        status, _ = self.upload("2026-11-10", "S00005.RAW", data, chunk=1500, sha="1" * 64)
        self.assertEqual(status, 409)

    def test_auth(self):
        self.assertEqual(self.req("GET", "/v1/mote1/2026-11-10/S00001.RAW", token=None)[0], 401)
        self.assertEqual(self.req("GET", "/v1/mote1/2026-11-10/S00001.RAW", token="x" * 32)[0], 401)
        self.assertEqual(self.req("GET", "/v1/mote1/2026-11-10/S00001.RAW", token=OTHER)[0], 403)

    def test_path_validation(self):
        for path in ["/v1/mote1/2026-11-10/../../etc", "/v1/mote1/2026-13-40/S00001.RAW",
                     "/v1/mote1/2026-11-10/RECORDS.CSV", "/v1/mote1/x/S00001.RAW"]:
            self.assertIn(self.req("GET", path)[0], (400, 404), path)

    def test_complete_seals_with_manifest_last_and_filters_records(self):
        a, b = os.urandom(1200), os.urandom(800)
        self.upload("2026-11-10", "S00010.RAW", a)
        self.upload("2026-11-10", "S00011.RAW", b)
        records = "file,start_utc\nS00010.RAW,2026-11-10T01:00:00Z\nS00099.RAW,2026-11-09T01:00:00Z\n"
        status, body = self.req("POST", "/v1/mote1/2026-11-10/complete",
                                json.dumps({"files": ["S00010.RAW", "S00011.RAW"], "records": records}).encode())
        self.assertEqual((status, body["files"]), (201, 2))
        d = self.root / "mote1/2026-11-10"
        manifest = (d / "NIGHT_COMPLETE").read_text().splitlines()
        self.assertEqual(manifest[0], "file,bytes,sha256")
        self.assertIn(f"S00010.RAW,1200,{hashlib.sha256(a).hexdigest()}", manifest)
        self.assertIn(f"S00011.RAW,800,{hashlib.sha256(b).hexdigest()}", manifest)
        self.assertEqual((d / "RECORDS.CSV").read_text(), "file,start_utc\nS00010.RAW,2026-11-10T01:00:00Z\n")
        # sealed: no more uploads, and the next session that date gets -2
        status, _ = self.req("PUT", "/v1/mote1/2026-11-10/S00012.RAW?offset=0&total=5&sha256=" + "0" * 64, b"12345")
        self.assertEqual(status, 409)
        self.assertEqual(self.req("POST", "/v1/mote1/session?date=2026-11-10")[1]["night"], "2026-11-10-2")

    def test_complete_refuses_missing_file(self):
        self.upload("2026-11-10", "S00020.RAW", b"abc")
        status, body = self.req("POST", "/v1/mote1/2026-11-10/complete",
                                json.dumps({"files": ["S00020.RAW", "S00021.RAW"]}).encode())
        self.assertEqual((status, body.get("file")), (409, "S00021.RAW"))
        self.assertFalse((self.root / "mote1/2026-11-10/NIGHT_COMPLETE").exists())

    def test_session_returns_same_unsealed_night(self):
        self.assertEqual(self.req("POST", "/v1/mote1/session?date=2026-11-11")[1]["night"], "2026-11-11")
        self.assertEqual(self.req("POST", "/v1/mote1/session?date=2026-11-11")[1]["night"], "2026-11-11")
        self.assertEqual(self.req("POST", "/v1/mote1/session?date=nope")[0], 400)

    def test_disk_low_refuses(self):
        self.store.min_free = 1 << 62
        status, _ = self.req("PUT", "/v1/mote1/2026-11-10/S00030.RAW?offset=0&total=5", b"12345")
        self.assertEqual(status, 507)


class TokensTest(unittest.TestCase):
    def test_load(self):
        with tempfile.NamedTemporaryFile("w", delete=False) as f:
            f.write("# devices\nmote1 " + TOKEN + "\n\n")
        try:
            self.assertEqual(mr.load_tokens(Path(f.name)), {TOKEN: "mote1"})
        finally:
            os.unlink(f.name)


class RetentionTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.acks = self.root / "_acks"

    def tearDown(self):
        self.tmp.cleanup()

    def night(self, name, sealed=True):
        d = self.root / "mote1" / name
        d.mkdir(parents=True)
        data = name.encode()
        (d / "S00001.RAW").write_bytes(data)
        (d / "S00001.RAW.sha256").write_text(hashlib.sha256(data).hexdigest() + "\n")
        if sealed:
            (d / "NIGHT_COMPLETE").write_text(
                f"file,bytes,sha256\nS00001.RAW,{len(data)},{hashlib.sha256(data).hexdigest()}\n")
            (d / "RECORDS.CSV").write_text("file,start_utc\n")
        return d, hashlib.sha256(data).hexdigest()

    def ack(self, name, digest):
        p = self.acks / "mote1" / f"{name}.TRANSCRIBED"
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(digest + "\n")

    def test_policy(self):
        today = dt.date(2026, 12, 31)
        old_acked, d1 = self.night("2026-11-20")       # 41 days, acked -> delete
        self.ack("2026-11-20", d1)
        old_unacked, _ = self.night("2026-11-21")      # 40 days, no ack -> hold
        warn, _ = self.night("2026-12-04")             # 27 days, no ack -> warn
        fresh, _ = self.night("2026-12-30")            # kept
        self.night("2026-11-01", sealed=False)         # unsealed, old -> reported
        rep = ret.sweep(self.root, self.acks, today)
        self.assertEqual(rep["deleted"], ["mote1/2026-11-20"])
        self.assertEqual(rep["held"], ["mote1/2026-11-21"])
        self.assertEqual(rep["warn"], ["mote1/2026-12-04"])
        self.assertEqual(rep["unsealed"], ["mote1/2026-11-01"])
        self.assertEqual(rep["kept"], 1)
        self.assertFalse((old_acked / "S00001.RAW").exists())
        self.assertFalse((old_acked / "S00001.RAW.sha256").exists())
        self.assertTrue((old_acked / "NIGHT_COMPLETE").exists())
        self.assertTrue((old_unacked / "S00001.RAW").exists())
        self.assertTrue((warn / "S00001.RAW").exists())
        # second run: pruned night is silent
        self.assertNotIn("mote1/2026-11-20", ret.sweep(self.root, self.acks, today)["deleted"])

    def test_partial_ack_is_not_an_ack(self):
        d, digest = self.night("2026-11-20")
        (d / "S00002.RAW").write_bytes(b"zz")
        with (d / "NIGHT_COMPLETE").open("a") as f:
            f.write(f"S00002.RAW,2,{hashlib.sha256(b'zz').hexdigest()}\n")
        self.ack("2026-11-20", digest)
        rep = ret.sweep(self.root, self.acks, dt.date(2026, 12, 31))
        self.assertEqual(rep["held"], ["mote1/2026-11-20"])

    @unittest.skipIf(os.geteuid() == 0, "root reads anything")
    def test_unreadable_ack_dir_is_reported(self):
        self.night("2026-11-20")
        sub = self.acks / "mote1"
        sub.mkdir(parents=True)
        sub.chmod(0o000)
        try:
            rep = ret.sweep(self.root, self.acks, dt.date(2026, 12, 31))
        finally:
            sub.chmod(0o755)
        self.assertEqual(rep["unreadable_acks"], [str(sub)])

    def test_dry_run_deletes_nothing(self):
        d, digest = self.night("2026-11-20")
        self.ack("2026-11-20", digest)
        rep = ret.sweep(self.root, self.acks, dt.date(2026, 12, 31), dry_run=True)
        self.assertEqual(rep["deleted"], ["mote1/2026-11-20"])
        self.assertTrue((d / "S00001.RAW").exists())


if __name__ == "__main__":
    unittest.main()
