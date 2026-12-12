"""Look up stock OTA metadata and inspect local QRing/Realtek images; never flash."""

import argparse
import hashlib
import json
import struct
import sys
from datetime import datetime, timezone
from pathlib import Path
from urllib.request import Request, urlopen

API_BASE = "https://api2.qcwxkjvip.com/qcwx/"
WRAPPER_SIZE = 0x50
PAYLOAD_OFFSET = 0x450
MAGIC = 0x81BDC3E5


def inspect_image(data, expected_hardware=None, expected_firmware=None):
    """Validate observed container invariants, not bootability or authenticity."""
    if len(data) <= PAYLOAD_OFFSET:
        raise ValueError("File is too short for this QRing/Realtek application format")
    magic, length1, length2, stored_sum = struct.unpack_from("<IIII", data)
    if magic != MAGIC:
        raise ValueError("Not the supported 0x81BDC3E5 QRing wrapper")

    def identity(start, end):
        field = data[start:end]
        if b"\0" not in field:
            raise ValueError("Unterminated wrapper identity")
        value = field.split(b"\0", 1)[0].decode("ascii")
        if not value or not all(32 <= ord(char) < 127 for char in value):
            raise ValueError("Invalid wrapper identity")
        return value

    firmware, hardware = identity(0x10, 0x30), identity(0x30, 0x50)
    flags, image_id, inner_crc, payload_length = struct.unpack_from("<HHHI", data, 0x52)
    computed_sum = sum(data[WRAPPER_SIZE:]) & 0xFFFFFFFF
    checks = {
        "wrapper_length_04": length1 == len(data) - WRAPPER_SIZE,
        "wrapper_length_08": length2 == len(data) - WRAPPER_SIZE,
        "wrapper_body_sum": stored_sum == computed_sum,
        "nested_payload_length": payload_length == len(data) - PAYLOAD_OFFSET,
    }
    if expected_hardware is not None:
        checks["expected_hardware"] = hardware == expected_hardware
    if expected_firmware is not None:
        checks["expected_firmware"] = firmware == expected_firmware
    stored_sha = data[0x1C4:0x1E4].hex()
    payload_sha = hashlib.sha256(data[PAYLOAD_OFFSET:]).hexdigest()
    return {
        "size": len(data), "sha256": hashlib.sha256(data).hexdigest(),
        "hardware": hardware, "firmware": firmware,
        "container_checks": checks, "container_checks_pass": all(checks.values()),
        "wrapper_body_sum": f"0x{stored_sum:08x}",
        "nested_header": {
            "ic_type": data[0x50], "secure_version": data[0x51],
            "control_flags": f"0x{flags:04x}", "image_id": f"0x{image_id:04x}",
            "crc16_field": f"0x{inner_crc:04x}", "payload_length": payload_length,
            "execution_base": f"0x{struct.unpack_from('<I', data, 0x6C)[0]:08x}",
            "git_version_raw": f"0x{struct.unpack_from('<I', data, 0xB0)[0]:08x}",
            "sha256_field_at_1c4": stored_sha,
            "payload_sha256": payload_sha,
            "sha_field_matches_payload": stored_sha == payload_sha,
        },
        "flash_ready": False,
        "limitations": [
            "Container checks do not validate signatures, boot policy, drivers, or recovery.",
            "Nested SHA field interpretation is provisional; mismatch is not proof of corruption.",
            "Matching hardware text alone does not establish compatibility with an installed image.",
        ],
    }


def api_json(path, body=None, token=None):
    headers = {"Accept": "application/json"}
    if token:
        headers["token"] = token
    if body is not None:
        headers["Content-Type"] = "application/json"
    request = Request(API_BASE + path, headers=headers,
                      data=None if body is None else json.dumps(body).encode())
    with urlopen(request, timeout=20) as response:
        return json.load(response)


def lookup(hardware, firmware, platform, china=False):
    token_reply = api_json("token/getToken?key=qcwx_android")
    token = token_reply.get("data")
    if token_reply.get("retCode") != 0 or not isinstance(token, str) or not token:
        raise ValueError("Vendor application-token request failed")
    endpoint = "app-update/last-ota" + ("/china" if china else "")
    body = {"appId": 1, "hardwareVersion": hardware, "romVersion": firmware, "os": platform}
    response = api_json(endpoint, body, token)
    # Token stays in memory. Do not send a MAC address or an account identifier.
    if response.get("retCode") not in (0, 60001):
        raise ValueError(f"Vendor lookup failed (retCode={response.get('retCode')})")
    if response.get("retCode") == 0:
        item = response.get("data")
        if not isinstance(item, dict) or item.get("hardwareVersion") != hardware:
            raise ValueError("Vendor returned missing or mismatched hardware metadata")
    return {"captured_at": datetime.now(timezone.utc).isoformat(),
            "endpoint": API_BASE + endpoint, "request": body, "response": response}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    inspect = commands.add_parser("inspect", help="Offline inspection; no BLE or network")
    inspect.add_argument("image", type=Path)
    inspect.add_argument("--hardware", help="Require an exact wrapper hardware identity")
    inspect.add_argument("--firmware", help="Require an exact wrapper firmware identity")
    query = commands.add_parser("lookup", help="Query vendor metadata without downloading or flashing")
    query.add_argument("--hardware", required=True)
    query.add_argument("--firmware", required=True, help="Query baseline; does not change the ring")
    query.add_argument("--platform", type=int, choices=(1, 2), default=1)
    query.add_argument("--china", action="store_true")
    for command in (inspect, query):
        command.add_argument("--output", type=Path)
    args = parser.parse_args()
    try:
        if args.command == "inspect":
            result = inspect_image(args.image.read_bytes(), args.hardware, args.firmware)
        else:
            result = lookup(args.hardware, args.firmware, args.platform, args.china)
        rendered = json.dumps(result, indent=2)
        if args.output:
            if args.command == "inspect" and args.output.resolve() == args.image.resolve():
                raise ValueError("Output must not overwrite the input firmware")
            args.output.parent.mkdir(parents=True, exist_ok=True)
            args.output.write_text(rendered + "\n", encoding="utf-8")
        print(rendered)
        return 0 if result.get("container_checks_pass", True) else 1
    except Exception as exc:
        print(f"Firmware inspection/lookup failed: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
