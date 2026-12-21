"""Compare the native and Python DOL validators on synthetic MEM1 layouts."""

import io
import os
import re
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

from tools.media import MediaError, validate_dol


MEM1_BASE = 0x80000000
MEM1_END = MEM1_BASE + 24 * 1024 * 1024
TEXT = MEM1_BASE + 0x1000
DATA = MEM1_BASE + 0x1800


def make_dol(sections, *, entry=TEXT, bss=(0, 0)):
    image = bytearray(0x140)
    struct.pack_into(">IIII", image, 0x100, 0x3860002A, 0x4E800020, 0x12345678, 0xABCD0000)
    for slot, file_offset, address, size in sections:
        struct.pack_into(">I", image, slot * 4, file_offset)
        struct.pack_into(">I", image, 0x48 + slot * 4, address)
        struct.pack_into(">I", image, 0x90 + slot * 4, size)
    struct.pack_into(">III", image, 0xD8, *bss, entry)
    return bytes(image)


class DolParityTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        executable = os.environ.get("AV_FLIPPER_NATIVE_DOL")
        if not executable:
            raise unittest.SkipTest("Set AV_FLIPPER_NATIVE_DOL to the built native DOL inspector.")
        cls.executable = Path(executable).resolve(strict=True)

    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="av-flipper-dol-parity-")
        self.addCleanup(temporary.cleanup)
        self.fixture = Path(temporary.name) / "homebrew fixture.dol"

    def run_native(self, image):
        self.fixture.write_bytes(image)
        return subprocess.run(
            [str(self.executable), str(self.fixture)],
            check=False,
            capture_output=True,
            text=True,
            timeout=20,
        )

    def test_accepts_common_loadable_layouts(self):
        text = (0, 0x100, TEXT, 8)
        data = (7, 0x108, DATA, 4)
        cases = (
            ("basic text and data", make_dol((text, data)), TEXT),
            ("entry at final full instruction", make_dol((text,), entry=TEXT + 4), TEXT + 4),
            ("last text and data slots", make_dol(((6, 0x100, TEXT, 4), (17, 0x108, DATA, 4))), TEXT),
            ("adjacent guest ranges", make_dol((text, (7, 0x108, TEXT + 8, 4))), TEXT),
            ("guest order different from header order", make_dol((text, (7, 0x108, MEM1_BASE, 4))), TEXT),
            ("overlapping file ranges", make_dol((text, (7, 0x102, DATA, 4))), TEXT),
            ("unaligned byte data", make_dol((text, (7, 0x10A, DATA + 1, 3))), TEXT),
            ("BSS crossing initialized ranges", make_dol((text, data), bss=(TEXT - 4, DATA - TEXT + 12)), TEXT),
            ("empty slots ignore stale metadata", make_dol((text, (7, 0xFFFFFFFF, 1, 0)), bss=(1, 0)), TEXT),
            (
                "ranges at both MEM1 edges",
                make_dol(((0, 0x100, MEM1_END - 4, 4), (7, 0x108, MEM1_BASE, 4)), entry=MEM1_END - 4),
                MEM1_END - 4,
            ),
        )
        for name, image, entry in cases:
            with self.subTest(case=name):
                layout = validate_dol(io.BytesIO(image), len(image))
                self.assertEqual(layout.entry_point, entry)
                result = self.run_native(image)
                self.assertEqual(result.returncode, 0, result.stderr)
                match = re.search(r"\bEntry 0x([0-9a-fA-F]+)\b", result.stdout)
                self.assertIsNotNone(match, result.stdout)
                self.assertEqual(int(match[1], 16), entry)

    def test_rejects_common_invalid_layouts(self):
        text = (0, 0x100, TEXT, 8)
        data = (7, 0x108, DATA, 4)
        cases = (
            ("empty image", b""),
            ("header cut short", make_dol((text,))[:0xFF]),
            ("section source in header", make_dol(((0, 0xFC, TEXT, 8),))),
            ("section source beyond EOF", make_dol(((0, 0x150, TEXT, 8),))),
            ("section crosses EOF", make_dol((text,))[:0x104]),
            ("no text section", make_dol((data,), entry=DATA)),
            ("entry in data instead of text", make_dol((text, data), entry=DATA)),
            ("unaligned entry", make_dol((text,), entry=TEXT + 2)),
            ("entry without full instruction", make_dol(((0, 0x100, TEXT, 7),), entry=TEXT + 4)),
            ("entry at text end", make_dol((text,), entry=TEXT + 8)),
            ("identical guest starts", make_dol((text, (7, 0x108, TEXT, 4)))),
            ("partially overlapping guest sections", make_dol((text, (7, 0x108, TEXT + 4, 8)))),
        )
        for name, image in cases:
            with self.subTest(case=name):
                with self.assertRaises(MediaError):
                    validate_dol(io.BytesIO(image), len(image))
                result = self.run_native(image)
                self.assertEqual(result.returncode, 1, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
