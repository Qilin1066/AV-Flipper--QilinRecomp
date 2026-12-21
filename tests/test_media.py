import hashlib
import io
import json
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch

from tools import media


def homebrew_dol():
    dol = bytearray(0x10C)
    for index, file_offset, address in ((0, 0x100, 0x80001000), (7, 0x104, 0x80001200)):
        struct.pack_into(">I", dol, index * 4, file_offset)
        struct.pack_into(">I", dol, 0x48 + index * 4, address)
        struct.pack_into(">I", dol, 0x90 + index * 4, 4)
    struct.pack_into(">III", dol, 0xD8, 0x80001180, 0x100, 0x80001000)
    struct.pack_into(">II", dol, 0x100, 0x4E800020, 0x11223344)
    return dol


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


def image_with_filesystem():
    raw = raw_image()
    offset = len(raw)
    table = bytearray()
    entries = (
        (0x01000000, 0, 4),
        (0x01000000, 0, 3),
        (0x00000007, 0x440, 4),
        (0x0100000F, 0, 4),
    )
    for entry in entries:
        table += struct.pack(">III", *entry)
    table += b"nested\0payload\0empty\0"
    struct.pack_into(">III", raw, 0x424, offset, len(table), len(table))
    return raw + table, offset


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

    def test_standalone_homebrew_dol_cli(self):
        dol = self.directory / "homebrew.dol"
        dol.write_bytes(homebrew_dol())
        command = [sys.executable, str(Path(media.__file__)), "--inspect-dol", str(dol), "--json"]
        result = subprocess.run(command, check=True, capture_output=True, text=True)
        report = json.loads(result.stdout)
        self.assertEqual(report["file_size"], 0x10C)
        self.assertEqual(report["layout"]["size"], 0x108)
        self.assertEqual(report["layout"]["entry_point"], 0x80001000)
        self.assertEqual(report["layout"]["bss_size"], 0x100)
        self.assertEqual([section["kind"] for section in report["layout"]["sections"]], ["text", "data"])
        dol.write_bytes(b"short")
        result = subprocess.run(command, check=False, capture_output=True, text=True)
        self.assertEqual(result.returncode, 1)
        self.assertEqual(json.loads(result.stdout)["status"], "error")

    def test_dol_allows_shared_source_and_ignores_empty_slots(self):
        dol = homebrew_dol()
        struct.pack_into(">I", dol, 4, 0xFFFFFFFF)
        struct.pack_into(">I", dol, 0x4C, 0xFFFFFFFF)
        struct.pack_into(">I", dol, 7 * 4, 0x100)
        layout = media.validate_dol(io.BytesIO(dol), len(dol))
        self.assertEqual(layout.sections[0].file_offset, layout.sections[1].file_offset)
        self.assertEqual(len(layout.sections), 2)

    def test_dol_rejects_invalid_loadable_sections_and_entry(self):
        for offset, value, error in (
            (0, 0xFC, "outside the file range"),
            (7 * 4, 0x10A, "outside the file range"),
            (0x48 + 7 * 4, 0x80001000, "overlap"),
            (0x48 + 7 * 4, 0xFFFFFFFD, "32-bit address space"),
            (0x90, 3, "entry instruction"),
            (0xD8, 0xFFFFFF80, "BSS"),
            (0xE0, 0x80001002, "entry instruction"),
            (0xE0, 0x80001200, "entry instruction"),
        ):
            with self.subTest(offset=offset, value=value):
                dol = homebrew_dol()
                struct.pack_into(">I", dol, offset, value)
                with self.assertRaisesRegex(media.MediaError, error):
                    media.validate_dol(io.BytesIO(dol), len(dol))

    def test_regional_gamecube_ids_preserve_the_disc_revision(self):
        games = {
            "GMBJ8P": "Super Monkey Ball",
            "GMBP8P": "Super Monkey Ball",
            "GM2J8P": "Super Monkey Ball 2",
            "GM2P8P": "Super Monkey Ball 2",
            "GFZJ01": "F-Zero GX",
            "GFZP01": "F-Zero GX",
        }
        for disc_id, game in games.items():
            for suffix, status in (("iso", "dol_verified"), ("rvz", "header_identified")):
                with self.subTest(disc_id=disc_id, suffix=suffix):
                    raw = raw_image(disc_id.encode("ascii"), game.encode("ascii"))
                    raw[7] = 2
                    path = self.directory / f"{disc_id}.{suffix}"
                    path.write_bytes(raw if suffix == "iso" else rvz_header(raw))
                    report = media.inventory(path)
                    self.assertEqual(report["status"], status)
                    self.assertEqual(report["game"], game)
                    self.assertEqual(report["disc_revision"], 2)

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

    def test_validate_nested_and_empty_directories(self):
        raw, offset = image_with_filesystem()
        iso = self.directory / "filesystem.iso"
        iso.write_bytes(raw)
        result = media.inventory(iso, validate_filesystem=True)
        self.assertEqual(result["filesystem_status"], "validated")
        self.assertEqual(result["filesystem"]["offset"], offset)
        self.assertEqual(result["filesystem"]["file_count"], 1)
        self.assertEqual(result["filesystem"]["directory_count"], 2)
        self.assertNotIn("filesystem", media.inventory(iso))

    def test_filesystem_rejects_truncated_table(self):
        raw, _ = image_with_filesystem()
        iso = self.directory / "filesystem.iso"
        iso.write_bytes(raw[:-1])
        result = media.inventory(iso, validate_filesystem=True)
        self.assertEqual(result["filesystem_status"], "invalid")
        self.assertIn("range is outside", result["filesystem_error"])

    def test_filesystem_rejects_bad_entries(self):
        for relative_offset, value, error in (
            (4, 1, "root entry"),
            (16, 1, "parent or end index"),
            (20, 5, "parent or end index"),
            (24, 0xFFFFFF, "name offset or terminator"),
            (24, 0x02000007, "invalid type"),
            (28, 0xFFFFFFFF, "outside the image"),
        ):
            with self.subTest(relative_offset=relative_offset, value=value):
                raw, offset = image_with_filesystem()
                struct.pack_into(">I", raw, offset + relative_offset, value)
                iso = self.directory / "filesystem.iso"
                iso.write_bytes(raw)
                result = media.inventory(iso, validate_filesystem=True)
                self.assertEqual(result["filesystem_status"], "invalid")
                self.assertIn(error, result["filesystem_error"])

    def test_compressed_filesystem_uses_tool_and_cleans_staging(self):
        compressed = rvz_header(raw_image())
        path = self.directory / "game.zip"
        with zipfile.ZipFile(path, "w") as archive:
            archive.writestr("../player-input.rvz", compressed)
        self.assertEqual(media.inventory(path, validate_filesystem=True)["filesystem_status"], "unavailable")

        def verify(command, **unused):
            self.assertEqual(command[:2], ["qilin-disc", "verify"])
            image = Path(command[2])
            self.assertEqual(image.name, "staged-disc.rvz")
            self.assertEqual(image.read_bytes(), compressed)
            return subprocess.CompletedProcess(command, 0, stdout="valid metadata", stderr="")

        with patch.object(media.subprocess, "run", side_effect=verify) as run:
            result = media.inventory(path, validate_filesystem=True, disc_tool="qilin-disc")
        self.assertEqual(result["filesystem_status"], "validated")
        self.assertEqual(result["filesystem_external_summary"], "valid metadata")
        self.assertFalse(Path(run.call_args.args[0][2]).exists())

    def test_dolphin_converts_a_zipped_wia_and_cleans_up(self):
        raw, _ = image_with_filesystem()
        compressed = rvz_header(raw)
        compressed[:4] = b"WIA\x01"
        compressed[0x34:0x48] = hashlib.sha1(compressed[:0x34]).digest()
        path = self.directory / "game.zip"
        with zipfile.ZipFile(path, "w") as archive:
            archive.writestr("nested/game.wia", compressed)

        def convert(command, **unused):
            self.assertEqual(command[:2], ["DolphinTool", "convert"])
            self.assertEqual(Path(command[3]).read_bytes(), compressed)
            self.assertEqual(command[6:8], ["-f", "iso"])
            self.assertEqual(Path(command[9]).parent, Path(command[5]).parent)
            Path(command[5]).write_bytes(raw)
            return subprocess.CompletedProcess(command, 0, stdout="", stderr="")

        with patch.object(media.subprocess, "run", side_effect=convert) as run:
            result = media.inventory(path, validate_filesystem=True, dolphin_tool="DolphinTool")
            self.assertEqual(result["filesystem_status"], "validated")
            self.assertEqual(result["filesystem"]["file_count"], 1)
            self.assertFalse(Path(run.call_args.args[0][5]).parent.exists())

    def test_dolphin_rejects_truncated_and_mismatched_output(self):
        raw, _ = image_with_filesystem()
        path = self.directory / "game.rvz"
        path.write_bytes(rvz_header(raw))
        changed_id = bytearray(raw)
        changed_id[:6] = b"GMBJ8P"

        for content, expected in ((raw[:-1], "size does not match"), (changed_id, "header does not match")):
            with self.subTest(expected=expected):
                def convert(command, **unused):
                    Path(command[5]).write_bytes(content)
                    return subprocess.CompletedProcess(command, 0, stdout="", stderr="")

                with patch.object(media.subprocess, "run", side_effect=convert):
                    result = media.inventory(path, validate_filesystem=True, dolphin_tool="DolphinTool")
                self.assertEqual(result["filesystem_status"], "invalid")
                self.assertIn(expected, result["filesystem_error"])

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
