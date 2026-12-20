import hashlib
import struct
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch

from tools import media


def raw_image(disc_id=b"GMBE8P", title=b"Super Monkey Ball"):
    header = bytearray(0x440)
    header[:6] = disc_id
    header[0x1C:0x20] = media.GAMECUBE_MAGIC
    header[0x20:0x20 + len(title)] = title
    struct.pack_into(">I", header, 0x420, len(header))
    dol = bytearray(0x104)
    struct.pack_into(">I", dol, 0, 0x100)
    struct.pack_into(">I", dol, 0x48, 0x80001000)
    struct.pack_into(">I", dol, 0x90, 4)
    struct.pack_into(">I", dol, 0xE0, 0x80001000)
    return header + dol


def rvz_header(raw):
    disc = bytearray(0x90)
    struct.pack_into(">I", disc, 0, 1)
    disc[0x10:] = raw[:0x80]
    header = bytearray(0x48)
    header[:4] = b"RVZ\x01"
    struct.pack_into(">I", header, 0x0C, len(disc))
    header[0x10:0x24] = hashlib.sha1(disc).digest()
    struct.pack_into(">QQ", header, 0x24, len(raw), len(header) + len(disc))
    header[0x34:] = hashlib.sha1(header[:0x34]).digest()
    return header + disc


class MediaTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.directory = Path(self.temp.name)

    def test_raw_layout_and_truncation(self):
        raw = raw_image()
        iso = self.directory / "test.iso"
        iso.write_bytes(raw)
        self.assertEqual(media.inventory(iso)["status"], "dol_verified")
        self.assertEqual(media.read_gamecube_dol(iso), raw[0x440:])
        iso.write_bytes(raw[:-1])
        self.assertEqual(media.inventory(iso)["status"], "error")
        with self.assertRaises(media.MediaError):
            media.read_gamecube_dol(iso)

    def test_zip_ignores_sidecars_and_rejects_multiple_images(self):
        compressed = rvz_header(raw_image(b"GM2E8P", b"Super Monkey Ball 2"))
        path = self.directory / "game.zip"
        with zipfile.ZipFile(path, "w") as archive:
            archive.writestr("game.rvz", compressed)
            archive.writestr("README.TXT", "example sidecar")
        record = media.inventory(path)
        self.assertEqual(record["disc_id"], "GM2E8P")
        self.assertEqual(record["status"], "header_identified")
        self.assertNotIn("dol_sha256", record)
        with zipfile.ZipFile(path, "a") as archive:
            archive.writestr("another.gcm", raw_image())
        self.assertEqual(media.inventory(path)["status"], "error")

    def test_rvz_disc_metadata_checksum_is_validated(self):
        compressed = rvz_header(raw_image())
        compressed[0x58] ^= 1
        path = self.directory / "bad.rvz"
        path.write_bytes(compressed)
        self.assertIn("checksum mismatch", media.inventory(path)["error"])

    def test_arcade_filename_is_only_a_hint(self):
        path = self.directory / "arcade (Rev E).iso"
        raw = raw_image(b"GFZJ8P", b"F-Zero AX")
        path.write_bytes(raw)
        record = media.inventory(path)
        self.assertEqual(record["arcade_revision_filename_hint"], "E")
        self.assertIsNone(record["arcade_revision"])
        self.assertFalse(record["matches_local_ax_dol"])
        path.write_bytes(raw_image(b"GFZJ8P", b"VirtuaStriker2002"))
        self.assertEqual(media.inventory(path)["status"], "error")
        local_dol_digest = hashlib.sha256(raw[0x440:]).hexdigest()
        with patch.object(media, "LOCAL_AX_DOL_SHA256", local_dol_digest):
            record = media.inventory(path)
        self.assertTrue(record["matches_local_ax_dol"])
        self.assertIsNone(record["arcade_revision"])


if __name__ == "__main__":
    unittest.main()
