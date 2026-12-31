"""Production signer boundary tests with an ephemeral P-256 identity."""
import hashlib
import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import ec

import release_ota as ota
from build_firmware_assets import write_esp_manifest, write_sha256s


class ReleaseOta(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.d = self.root / "heltec_v42"
        self.d.mkdir()
        self.key = ec.generate_private_key(ec.SECP256R1())
        self.pub = self.key.public_key()
        self.tag = ota.firmware_version(self.d.name).split("-")[0]
        app = bytearray(512)
        app[0], app[12], app[23] = 0xe9, 9, 1
        app[32:36] = bytes.fromhex("3254cdab")
        app.extend(f"openhop-app:{self.d.name}:{self.tag}\0".encode())
        app.extend(self.pub.public_bytes(serialization.Encoding.X962,
                                        serialization.PublicFormat.UncompressedPoint).hex().encode())
        app.extend(hashlib.sha256(app).digest())
        boot, table = b"boot", b"table"
        factory = boot.ljust(32768, b"\xff") + table.ljust(32768, b"\xff") + app
        for name, data in (("bootloader.bin", boot), ("partitions.bin", table),
                           ("firmware.bin", app), ("firmware.factory.bin", factory)):
            (self.d / name).write_bytes(data)
        write_esp_manifest(self.d.name, self.d)
        self.rehash()

    def rehash(self):
        write_sha256s(self.d, [p for p in self.d.iterdir() if p.name != "SHA256SUMS.txt"])

    def test_signature_tamper_even_with_new_checksums(self):
        ota.process([self.d], self.tag, self.pub, self.key)
        ota.process([self.d], self.tag, self.pub)
        sidecar = self.d / "ota.txt"
        raw = bytearray(sidecar.read_bytes())
        raw[-2] = ord("0") if raw[-2] != ord("0") else ord("1")
        sidecar.write_bytes(raw)
        self.rehash()
        with self.assertRaises(InvalidSignature):
            ota.process([self.d], self.tag, self.pub)

    def test_no_stale_or_wrong_signer(self):
        with self.assertRaises(ValueError):
            ota.process([self.d], self.tag, self.pub)
        with self.assertRaises(ValueError):
            ota.process([self.d], self.tag, self.pub, ec.generate_private_key(ec.SECP256R1()))
        with self.assertRaises(ValueError):
            ota.process([self.d], "v0.0.0", self.pub, self.key)
        self.assertFalse((self.d / "ota.txt").exists())

    def test_handoff_bound_to_selection(self):
        self.assertEqual(ota.selected(self.root, json.dumps([self.d.name])), [self.d])
        for selection in ([], ["../src"], ["heltec_v3"], [self.d.name] * 2):
            with self.assertRaises(ValueError):
                ota.selected(self.root, json.dumps(selection))
        (self.d / "other").touch()
        with self.assertRaises(ValueError):
            ota.process([self.d], self.tag, self.pub, self.key)

    def test_dfu_not_signed(self):
        d = self.root / "heltec_t114"
        d.mkdir()
        for ext in ("uf2", "zip", "hex"):
            (d / ("firmware." + ext)).write_bytes(b"fixture")
        write_sha256s(d, list(d.iterdir()))
        with patch.object(ota, "sign", side_effect=AssertionError):
            ota.process([d], self.tag, self.pub, self.key)
        self.assertFalse((d / "ota.txt").exists())


if __name__ == "__main__":
    unittest.main()
