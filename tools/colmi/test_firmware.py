"""Offline rejection tests: no vendor firmware, Bluetooth, or network required."""

import struct
import unittest
from unittest.mock import patch

from firmware import MAGIC, inspect_image, lookup


def fixture():
    data = bytearray(0x460)
    struct.pack_into("<III", data, 0, MAGIC, len(data) - 0x50, len(data) - 0x50)
    data[0x10:0x14] = b"TEST"
    data[0x30:0x34] = b"HW01"
    struct.pack_into("<I", data, 0x58, len(data) - 0x450)
    struct.pack_into("<I", data, 0x0C, sum(data[0x50:]))
    return data


class InspectionTests(unittest.TestCase):
    def test_matching_container_is_never_flash_authorization(self):
        report = inspect_image(fixture(), "HW01", "TEST")
        self.assertTrue(report["container_checks_pass"])
        self.assertFalse(report["flash_ready"])

    def test_wrong_hardware_or_version_rejected(self):
        for hw, fw in [("HW02", "TEST"), ("HW01", "NEWER")]:
            self.assertFalse(inspect_image(fixture(), hw, fw)["container_checks_pass"])

    def test_truncation_and_body_corruption_detected(self):
        data = fixture()
        self.assertFalse(inspect_image(data[:-1])["container_checks_pass"])
        data[-1] ^= 1
        self.assertFalse(inspect_image(data)["container_checks_pass"])

    def test_invalid_and_short_images_rejected(self):
        for data in (b"", bytes(100), bytes(0x460)):
            with self.assertRaises(ValueError):
                inspect_image(data)

    def test_malformed_identity_rejected(self):
        data = fixture()
        data[0x10:0x30] = b"X" * 32
        with self.assertRaises(ValueError):
            inspect_image(data)

    @patch("firmware.api_json")
    def test_lookup_rejects_wrong_model(self, api):
        api.side_effect = [{"retCode": 0, "data": "test-token"},
                           {"retCode": 0, "data": {"hardwareVersion": "OTHER"}}]
        with self.assertRaises(ValueError):
            lookup("HW01", "TEST", 1)

    @patch("firmware.api_json")
    def test_no_update_is_valid_and_token_is_not_saved(self, api):
        api.side_effect = [{"retCode": 0, "data": "test-token"},
                           {"retCode": 60001, "message": "No upgraded version"}]
        report = lookup("HW01", "TEST", 1)
        self.assertNotIn("test-token", str(report))
        self.assertNotIn("mac", report["request"])
        self.assertEqual(report["response"]["retCode"], 60001)


if __name__ == "__main__":
    unittest.main()
