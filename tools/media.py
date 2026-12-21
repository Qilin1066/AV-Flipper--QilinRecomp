#!/usr/bin/env python3
"""Identify and validate local AV-Flipper disc inputs."""

import argparse
import hashlib
import json
import re
import shutil
import struct
import subprocess
import tempfile
import zipfile
import zlib
from contextlib import contextmanager
from dataclasses import asdict, dataclass
from pathlib import Path
from typing import BinaryIO, Iterator


GAMECUBE_MAGIC = bytes.fromhex("c2339f3d")
GAMES = {
    "GMBE8P": ("Super Monkey Ball", "GameCube"),
    "GMBJ8P": ("Super Monkey Ball", "GameCube"),
    "GMBP8P": ("Super Monkey Ball", "GameCube"),
    "GM2E8P": ("Super Monkey Ball 2", "GameCube"),
    "GM2J8P": ("Super Monkey Ball 2", "GameCube"),
    "GM2P8P": ("Super Monkey Ball 2", "GameCube"),
    "GFZE01": ("F-Zero GX", "GameCube"),
    "GFZJ01": ("F-Zero GX", "GameCube"),
    "GFZP01": ("F-Zero GX", "GameCube"),
    "GFZJ8P": ("F-Zero AX", "Triforce"),
}
RAW_SUFFIXES = {".iso", ".gcm"}
COMPRESSED_MAGICS = {".rvz": b"RVZ\x01", ".wia": b"WIA\x01"}
IMAGE_SUFFIXES = RAW_SUFFIXES | COMPRESSED_MAGICS.keys()
INPUT_SUFFIXES = IMAGE_SUFFIXES | {".zip"}
WIA_HEADER_SIZE = 0x48
DOL_OFFSET_HEADER_SIZE = 0x424
FST_HEADER_SIZE = 0x430
DOL_HEADER_SIZE = 0x100
DOL_TEXT_SLOTS = 7
DOL_SECTION_SLOTS = 18
MAX_DOL_SIZE = 64 * 1024 * 1024
FST_ENTRY = struct.Struct(">III")
MAX_FST_SIZE = 64 * 1024 * 1024
# The two local images labeled Rev E share this DOL despite different disc titles.
LOCAL_AX_DOL_SHA256 = "76ef377c246685a80f537ab395aa7092d30db95dedbe351791f98471a1bfbd6a"


class MediaError(ValueError):
    """A media file is unsupported or its format is inconsistent."""


@dataclass(frozen=True)
class DolSection:
    kind: str
    slot: int
    file_offset: int
    address: int
    size: int


@dataclass(frozen=True)
class DolLayout:
    size: int
    entry_point: int
    bss_address: int
    bss_size: int
    sections: tuple[DolSection, ...]


@contextmanager
def open_image(path: Path) -> Iterator[tuple[BinaryIO, int, Path]]:
    suffix = path.suffix.lower()
    if suffix in IMAGE_SUFFIXES:
        with path.open("rb") as stream:
            stream.seek(0, 2)
            size = stream.tell()
            stream.seek(0)
            yield stream, size, path
        return
    if suffix != ".zip":
        raise MediaError("Expected an ISO, GCM, RVZ, WIA, or ZIP file.")
    with zipfile.ZipFile(path) as archive:
        images = [
            item
            for item in archive.infolist()
            if not item.is_dir() and Path(item.filename).suffix.lower() in IMAGE_SUFFIXES
        ]
        if len(images) != 1:
            raise MediaError(f"ZIP must contain exactly one disc image, found {len(images)}.")
        (item,) = images
        if item.flag_bits & 1:
            raise MediaError("ZIP disc image is encrypted.")
        with archive.open(item) as stream:
            yield stream, item.file_size, Path(item.filename)


def staged_image(path: Path, directory: Path) -> Path:
    """Use a direct image or stream the only ZIP image to a caller-owned temporary directory."""
    if path.suffix.lower() in IMAGE_SUFFIXES:
        return path
    with open_image(path) as (stream, size, member):
        if size > shutil.disk_usage(directory).free:
            raise MediaError(f"ZIP member needs {size:,} bytes of temporary disk space.")
        destination = directory / f"staged-disc{member.suffix.lower()}"
        with destination.open("xb") as file:
            shutil.copyfileobj(stream, file, length=1024 * 1024)
    return destination


def read_exact(stream: BinaryIO, size: int) -> bytes:
    data = stream.read(size)
    if len(data) != size:
        raise MediaError("The image ended before the expected data.")
    return data


def u32(data: bytes, offset: int) -> int:
    return struct.unpack_from(">I", data, offset)[0]


def compressed_header(stream: BinaryIO, size: int, suffix: str) -> tuple[bytes, int]:
    # Dolphin's WiaAndRvz.md defines the checksums and embedded disc header.
    header = read_exact(stream, WIA_HEADER_SIZE)
    if header[:4] != COMPRESSED_MAGICS[suffix]:
        raise MediaError("Filename extension and compressed image signature disagree.")
    disc_struct_size = u32(header, 0x0C)
    iso_size, container_size = struct.unpack_from(">QQ", header, 0x24)
    if not 0x90 <= disc_struct_size <= 0x1000:
        raise MediaError("Invalid compressed image disc header size.")
    if iso_size < DOL_OFFSET_HEADER_SIZE or container_size != size or WIA_HEADER_SIZE + disc_struct_size > size:
        raise MediaError("Compressed image sizes are inconsistent.")
    if hashlib.sha1(header[:0x34]).digest() != header[0x34:]:
        raise MediaError("Compressed image header checksum mismatch.")
    disc = read_exact(stream, disc_struct_size)
    if hashlib.sha1(disc).digest() != header[0x10:0x24]:
        raise MediaError("Embedded disc header checksum mismatch.")
    if u32(disc, 0) != 1:
        raise MediaError("The compressed image does not describe a GameCube-format disc.")
    return disc[0x10:0x90], iso_size


def disc_id(header: bytes) -> str:
    if header[0x1C:0x20] != GAMECUBE_MAGIC:
        raise MediaError("GameCube disc magic is missing.")
    raw_id = header[:6]
    if re.fullmatch(rb"[A-Z0-9]{6}", raw_id) is None:
        raise MediaError("Invalid GameCube disc ID.")
    return raw_id.decode("ascii")


def validate_dol(stream: BinaryIO, size: int, *, offset: int = 0) -> DolLayout:
    """Validate a DOL's metadata in a seekable stream without reading its sections."""
    if offset < 0 or size < DOL_HEADER_SIZE:
        raise MediaError("DOL header lies outside the file range.")
    stream.seek(offset)
    dol = read_exact(stream, DOL_HEADER_SIZE)
    file_offsets = struct.unpack_from(f">{DOL_SECTION_SLOTS}I", dol)
    addresses = struct.unpack_from(f">{DOL_SECTION_SLOTS}I", dol, 0x48)
    sizes = struct.unpack_from(f">{DOL_SECTION_SLOTS}I", dol, 0x90)
    bss_address, bss_size, entry = struct.unpack_from(">III", dol, 0xD8)
    if bss_address + bss_size > 1 << 32:
        raise MediaError("The DOL BSS exceeds the 32-bit address space.")
    sections = []
    end = DOL_HEADER_SIZE
    for index, (start, address, length) in enumerate(zip(file_offsets, addresses, sizes)):
        if length == 0:
            continue
        if start < DOL_HEADER_SIZE or start + length > size:
            raise MediaError("A DOL section lies outside the file range.")
        if address + length > 1 << 32:
            raise MediaError("A DOL section exceeds the 32-bit address space.")
        if index < DOL_TEXT_SLOTS:
            section = DolSection("text", index, start, address, length)
        else:
            section = DolSection("data", index - DOL_TEXT_SLOTS, start, address, length)
        sections.append(section)
        end = max(end, start + length)
    by_address = sorted(sections, key=lambda section: section.address)
    for before, after in zip(by_address, by_address[1:]):
        if before.address + before.size > after.address:
            raise MediaError("DOL loadable sections overlap in guest memory.")
    if entry % 4 or not any(
        section.kind == "text" and section.address <= entry and entry + 4 <= section.address + section.size
        for section in sections
    ):
        raise MediaError("DOL entry instruction is outside aligned text.")
    return DolLayout(end, entry, bss_address if bss_size else 0, bss_size, tuple(sections))


def dol_layout(stream: BinaryIO, image_size: int, header: bytes) -> tuple[int, int]:
    offset = u32(header, 0x420)
    if not DOL_OFFSET_HEADER_SIZE <= offset <= image_size - DOL_HEADER_SIZE:
        raise MediaError("DOL offset lies outside the image.")
    layout = validate_dol(stream, image_size - offset, offset=offset)
    if layout.size > MAX_DOL_SIZE:
        raise MediaError("The embedded DOL exceeds the supported size.")
    return offset, layout.size


def validate_gamecube_filesystem(stream: BinaryIO, image_size: int, header: bytes) -> dict[str, int]:
    """Validate FST metadata in a raw GameCube-format volume."""
    disc_id(header)
    if len(header) < FST_HEADER_SIZE:
        raise MediaError("The disc header has no complete filesystem table information.")
    fst_offset, fst_size, reserved_size = struct.unpack_from(">III", header, 0x424)
    if fst_offset < 0x440 or fst_size < FST_ENTRY.size or fst_offset + fst_size > image_size:
        raise MediaError("The filesystem table range is outside the image.")
    if fst_size > reserved_size or fst_size > MAX_FST_SIZE:
        raise MediaError("The filesystem table size exceeds its reserved space or the parser limit.")
    stream.seek(fst_offset)
    table = read_exact(stream, fst_size)

    root_type_name, root_parent, entry_count = FST_ENTRY.unpack_from(table)
    names_start = entry_count * FST_ENTRY.size
    if root_type_name != 1 << 24 or root_parent != 0 or entry_count < 1 or names_start > fst_size:
        raise MediaError("Invalid filesystem root entry.")

    last_name_terminator = table.rfind(b"\0", names_start)
    directories = [(0, entry_count)]
    directory_count = 0
    for index in range(1, entry_count):
        while index == directories[-1][1]:
            directories.pop()
        type_name, position, bound = FST_ENTRY.unpack_from(table, index * FST_ENTRY.size)
        entry_type = type_name >> 24
        name_start = names_start + (type_name & 0xFFFFFF)
        if name_start >= last_name_terminator or table[name_start] == 0:
            raise MediaError(f"Filesystem entry {index} has an invalid name offset or terminator.")
        if entry_type == 0:
            if position + bound > image_size:
                raise MediaError(f"Filesystem entry {index} references data outside the image.")
        elif entry_type == 1:
            parent, parent_end = directories[-1]
            if position != parent or not index < bound <= parent_end:
                raise MediaError(f"Filesystem directory {index} has an invalid parent or end index.")
            directories.append((index, bound))
            directory_count += 1
        else:
            raise MediaError(f"Filesystem entry {index} has an invalid type.")

    return {
        "offset": fst_offset,
        "size": fst_size,
        "file_count": entry_count - directory_count - 1,
        "directory_count": directory_count,
    }


def read_gamecube_dol(path: Path) -> bytes:
    """Read a validated DOL from a raw GameCube-format image or a ZIP member."""
    with open_image(path) as (stream, size, member):
        if member.suffix.lower() not in RAW_SUFFIXES:
            raise MediaError("DOL access requires ISO or GCM data. RVZ and WIA inventory reads only metadata.")
        header = read_exact(stream, DOL_OFFSET_HEADER_SIZE)
        disc_id(header)
        offset, length = dol_layout(stream, size, header)
        stream.seek(offset)
        return read_exact(stream, length)


def convert_gamecube_iso(path: Path, directory: Path, dolphin_tool: str) -> Path:
    """Convert a GameCube RVZ or WIA to ISO in a caller-owned temporary directory."""
    image = staged_image(path, directory)
    with open_image(image) as (stream, size, member):
        suffix = member.suffix.lower()
        if suffix not in COMPRESSED_MAGICS:
            raise MediaError("DolphinTool conversion expects a GameCube RVZ or WIA.")
        header, iso_size = compressed_header(stream, size, suffix)
        disc_id(header)

    if iso_size > shutil.disk_usage(directory).free:
        raise MediaError(f"DolphinTool needs {iso_size:,} bytes for the temporary ISO.")
    output = directory / "converted-disc.iso"
    result = subprocess.run(
        [dolphin_tool, "convert", "-i", str(image), "-o", str(output), "-f", "iso",
         "-u", str(directory / "dolphin-user")],
        capture_output=True,
        text=True,
        errors="replace",
        check=False,
    )
    if result.returncode:
        detail = result.stderr.strip() or result.stdout.strip()
        message = f"DolphinTool conversion failed (exit {result.returncode})."
        raise MediaError(f"{message} {detail.splitlines()[-1]}" if detail else message)
    if not output.is_file():
        raise MediaError("DolphinTool did not produce an ISO.")
    with output.open("rb") as stream:
        stream.seek(0, 2)
        if stream.tell() != iso_size:
            raise MediaError("Converted ISO size does not match the compressed image metadata.")
        stream.seek(0)
        if read_exact(stream, len(header)) != header:
            raise MediaError("Converted ISO header does not match the compressed image metadata.")
    return output


def verify_compressed_filesystem(path: Path, disc_tool: str) -> dict[str, str]:
    with tempfile.TemporaryDirectory(prefix="av-flipper-disc-") as directory:
        image = staged_image(path, Path(directory))
        result = subprocess.run(
            [disc_tool, "verify", str(image)],
            capture_output=True,
            text=True,
            errors="replace",
            check=False,
        )
    if result.returncode:
        detail = result.stderr.strip() or result.stdout.strip() or f"qilin-disc exited {result.returncode}."
        return {"filesystem_status": "failed", "filesystem_error": detail}
    return {"filesystem_status": "validated", "filesystem_external_summary": result.stdout.strip()}


def inventory(
    path: Path, *, validate_filesystem: bool = False, disc_tool: str | None = None,
    dolphin_tool: str | None = None,
) -> dict:
    report = {"path": str(path)}
    try:
        with open_image(path) as (stream, size, member):
            suffix = member.suffix.lower()
            if path.suffix.lower() == ".zip":
                report["archive_member"] = member.as_posix()
            report["format"] = suffix[1:]
            report["image_size"] = size
            compressed = suffix in COMPRESSED_MAGICS
            if compressed:
                header, _ = compressed_header(stream, size, suffix)
            else:
                header_size = FST_HEADER_SIZE if validate_filesystem else DOL_OFFSET_HEADER_SIZE
                header = read_exact(stream, header_size)
            key = disc_id(header)
            title = header[0x20:0x80].split(b"\0", 1)[0].decode("ascii", "replace").strip()
            report.update(disc_id=key, disc_number=header[6], disc_revision=header[7], disc_title=title)
            if key not in GAMES:
                raise MediaError("Disc ID is outside the AV-Flipper inventory.")
            game, platform = GAMES[key]
            if compressed:
                report["status"] = "header_identified"
            else:
                offset, length = dol_layout(stream, size, header)
                stream.seek(offset)
                digest = hashlib.sha256()
                remaining = length
                while remaining:
                    data = read_exact(stream, min(remaining, 1024 * 1024))
                    digest.update(data)
                    remaining -= len(data)
                report.update(
                    status="dol_verified", dol_offset=offset, dol_size=length, dol_sha256=digest.hexdigest()
                )
            if platform == "Triforce":
                same_dol = report.get("dol_sha256") == LOCAL_AX_DOL_SHA256
                if title.casefold() != "f-zero ax" and not same_dol:
                    raise MediaError("Triforce image lacks a matching F-Zero AX title or known local executable.")
                hint = re.search(r"\brev[ ._-]+([cde])\b", member.name, flags=re.IGNORECASE)
                report["arcade_revision"] = None
                report["arcade_revision_filename_hint"] = hint[1].upper() if hint else None
                report["matches_local_ax_dol"] = same_dol
            report.update(game=game, platform=platform)
            if validate_filesystem:
                try:
                    if not compressed:
                        report["filesystem"] = validate_gamecube_filesystem(stream, size, header)
                        report["filesystem_status"] = "validated"
                    elif dolphin_tool:
                        with tempfile.TemporaryDirectory(prefix="av-flipper-disc-") as directory:
                            iso = convert_gamecube_iso(path, Path(directory), dolphin_tool)
                            with iso.open("rb") as stream:
                                raw_header = read_exact(stream, FST_HEADER_SIZE)
                                report["filesystem"] = validate_gamecube_filesystem(stream, iso.stat().st_size, raw_header)
                        report["filesystem_status"] = "validated"
                    elif disc_tool:
                        report.update(verify_compressed_filesystem(path, disc_tool))
                    else:
                        report.update(
                            filesystem_status="unavailable",
                            filesystem_error="Pass --dolphin-tool or --disc-tool to validate compressed images.",
                        )
                except OSError as error:
                    report.update(filesystem_status="unavailable", filesystem_error=str(error))
                except MediaError as error:
                    report.update(filesystem_status="invalid", filesystem_error=str(error))
    except (OSError, ValueError, RuntimeError, EOFError, zipfile.BadZipFile, zlib.error) as error:
        report.update(status="error", error=str(error))
    return report


def inspect_dol(path: Path, *, as_json: bool = False) -> int:
    report = {"path": str(path)}
    try:
        with path.open("rb") as stream:
            size = stream.seek(0, 2)
            layout = validate_dol(stream, size)
        report.update(status="validated", file_size=size, layout=asdict(layout))
    except (OSError, MediaError) as error:
        report.update(status="error", error=str(error))

    if as_json:
        print(json.dumps(report, indent=2))
    elif report["status"] == "error":
        print(f'{path} | {report["error"]}')
    else:
        print(f"{path} | DOL layout validated | entry 0x{layout.entry_point:08x}")
        for section in layout.sections:
            print(
                f"{section.kind}{section.slot} | guest 0x{section.address:08x} | "
                f"file offset 0x{section.file_offset:x} | {section.size} bytes"
            )
        if layout.bss_size:
            print(f"BSS | guest 0x{layout.bss_address:08x} | {layout.bss_size} bytes")
    return 0 if report["status"] == "validated" else 1


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path, help="Image, ZIP archive, directory, or standalone DOL to inspect.")
    parser.add_argument("--json", action="store_true", help="Print inventory records or DOL metadata as JSON.")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument(
        "--validate-filesystem",
        action="store_true",
        help="Validate the filesystem table and file ranges in each image.",
    )
    mode.add_argument("--inspect-dol", action="store_true", help="Validate a standalone homebrew DOL's layout.")
    readers = parser.add_mutually_exclusive_group()
    readers.add_argument("--disc-tool", help="Path to RVZ/WIA-capable qilin-disc.")
    readers.add_argument("--dolphin-tool", help="Path to DolphinTool for filesystem validation of RVZ and WIA.")
    args = parser.parse_args()
    path = args.path
    if args.inspect_dol:
        return inspect_dol(path, as_json=args.json)
    if path.is_dir():
        paths = sorted(item for item in path.rglob("*") if item.is_file() and item.suffix.lower() in INPUT_SUFFIXES)
    else:
        paths = [path]
    records = [
        inventory(item, validate_filesystem=args.validate_filesystem, disc_tool=args.disc_tool,
                  dolphin_tool=args.dolphin_tool)
        for item in paths
    ]
    if args.json:
        print(json.dumps(records, indent=2))
    elif not records:
        print(f"{path} contains no supported images.")
    else:
        for record in records:
            if record["status"] == "error":
                print(f'{record["path"]} | {record["error"]}')
                continue
            check = (
                "DOL layout validated" if record["status"] == "dol_verified" else "compressed header identified"
            )
            arcade_hint = record.get("arcade_revision_filename_hint")
            if arcade_hint:
                check += f", filename says arcade Rev {arcade_hint}"
            if record.get("matches_local_ax_dol"):
                check += ", matches local AX executable"
            if record.get("filesystem_status") == "validated":
                check += ", filesystem validated"
                if "filesystem" in record:
                    filesystem = record["filesystem"]
                    check += f' ({filesystem["file_count"]} files, {filesystem["directory_count"]} directories)'
                elif record["filesystem_external_summary"]:
                    check += f' ({record["filesystem_external_summary"]})'
            elif "filesystem_error" in record:
                check += f', {record["filesystem_error"]}'
            member = f' [{record["archive_member"]}]' if "archive_member" in record else ""
            print(f'{record["path"]}{member} | {record["game"]} ({record["disc_id"]}) | '
                  f'header revision {record["disc_revision"]}, {check}')
    success = bool(records) and all(
        record["status"] != "error"
        and (not args.validate_filesystem or record.get("filesystem_status") == "validated")
        for record in records
    )
    return 0 if success else 1


if __name__ == "__main__":
    raise SystemExit(main())
