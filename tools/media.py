#!/usr/bin/env python3
"""Identify local AV-Flipper disc inputs without extracting archives."""

import argparse
import hashlib
import json
import re
import struct
import zipfile
import zlib
from contextlib import contextmanager
from pathlib import Path
from typing import BinaryIO, Iterator


GAMECUBE_MAGIC = bytes.fromhex("c2339f3d")
GAMES = {
    "GMBE8P": ("Super Monkey Ball", "GameCube"),
    "GM2E8P": ("Super Monkey Ball 2", "GameCube"),
    "GFZE01": ("F-Zero GX", "GameCube"),
    "GFZJ8P": ("F-Zero AX", "Triforce"),
}
RAW_SUFFIXES = {".iso", ".gcm"}
COMPRESSED_MAGICS = {".rvz": b"RVZ\x01", ".wia": b"WIA\x01"}
IMAGE_SUFFIXES = RAW_SUFFIXES | COMPRESSED_MAGICS.keys()
INPUT_SUFFIXES = IMAGE_SUFFIXES | {".zip"}
WIA_HEADER_SIZE = 0x48
DOL_HEADER_SIZE = 0x100
MAX_DOL_SIZE = 64 * 1024 * 1024
# The two local images labeled Rev E share this DOL despite different disc titles.
LOCAL_AX_DOL_SHA256 = "76ef377c246685a80f537ab395aa7092d30db95dedbe351791f98471a1bfbd6a"


class MediaError(ValueError):
    """A media file is unsupported or its format is inconsistent."""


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


def read_exact(stream: BinaryIO, size: int) -> bytes:
    data = stream.read(size)
    if len(data) != size:
        raise MediaError("The image ended before the expected data.")
    return data


def u32(data: bytes, offset: int) -> int:
    return struct.unpack_from(">I", data, offset)[0]


def compressed_header(stream: BinaryIO, size: int, suffix: str) -> bytes:
    # Dolphin's WiaAndRvz.md defines the checksums and embedded disc header.
    header = read_exact(stream, WIA_HEADER_SIZE)
    if header[:4] != COMPRESSED_MAGICS[suffix]:
        raise MediaError("Filename extension and compressed image signature disagree.")
    disc_struct_size = u32(header, 0x0C)
    iso_size, container_size = struct.unpack_from(">QQ", header, 0x24)
    if not 0x90 <= disc_struct_size <= 0x1000:
        raise MediaError("Invalid compressed image disc header size.")
    if iso_size < 0x424 or container_size != size or WIA_HEADER_SIZE + disc_struct_size > size:
        raise MediaError("Compressed image sizes are inconsistent.")
    if hashlib.sha1(header[:0x34]).digest() != header[0x34:]:
        raise MediaError("Compressed image header checksum mismatch.")
    disc = read_exact(stream, disc_struct_size)
    if hashlib.sha1(disc).digest() != header[0x10:0x24]:
        raise MediaError("Embedded disc header checksum mismatch.")
    if u32(disc, 0) != 1:
        raise MediaError("The compressed image does not describe a GameCube-format disc.")
    return disc[0x10:0x90]


def disc_id(header: bytes) -> str:
    if header[0x1C:0x20] != GAMECUBE_MAGIC:
        raise MediaError("GameCube disc magic is missing.")
    raw_id = header[:6]
    if re.fullmatch(rb"[A-Z0-9]{6}", raw_id) is None:
        raise MediaError("Invalid GameCube disc ID.")
    return raw_id.decode("ascii")


def dol_layout(stream: BinaryIO, image_size: int, header: bytes) -> tuple[int, int]:
    offset = u32(header, 0x420)
    if not len(header) <= offset <= image_size - DOL_HEADER_SIZE:
        raise MediaError("DOL offset lies outside the image.")
    stream.seek(offset)
    dol = read_exact(stream, DOL_HEADER_SIZE)
    sections = struct.unpack_from(">18I", dol)
    addresses = struct.unpack_from(">18I", dol, 0x48)
    sizes = struct.unpack_from(">18I", dol, 0x90)
    entry = u32(dol, 0xE0)
    end = DOL_HEADER_SIZE
    entry_mapped = False
    for index, (start, address, size) in enumerate(zip(sections, addresses, sizes)):
        if size == 0:
            continue
        if start < DOL_HEADER_SIZE or start + size > min(image_size - offset, MAX_DOL_SIZE):
            raise MediaError("A DOL section lies outside the supported file range.")
        if address + size > 1 << 32:
            raise MediaError("A DOL section exceeds the 32-bit address space.")
        end = max(end, start + size)
        if index < 7 and address <= entry < address + size:
            entry_mapped = True
    if not entry_mapped or entry % 4:
        raise MediaError("DOL entry point is outside aligned text.")
    return offset, end


def read_gamecube_dol(path: Path) -> bytes:
    """Read a validated DOL from a raw GameCube-format image or a ZIP member."""
    with open_image(path) as (stream, size, member):
        if member.suffix.lower() not in RAW_SUFFIXES:
            raise MediaError("DOL access requires ISO or GCM data. RVZ and WIA inventory reads only metadata.")
        header = read_exact(stream, 0x424)
        disc_id(header)
        offset, length = dol_layout(stream, size, header)
        stream.seek(offset)
        return read_exact(stream, length)


def inventory(path: Path) -> dict:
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
                header = compressed_header(stream, size, suffix)
            else:
                header = read_exact(stream, 0x424)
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
    except (OSError, ValueError, RuntimeError, EOFError, zipfile.BadZipFile, zlib.error) as error:
        report.update(status="error", error=str(error))
    return report


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path, help="Image, ZIP archive, or directory to scan recursively.")
    parser.add_argument("--json", action="store_true", help="Print a JSON array of inventory records.")
    args = parser.parse_args()
    path = args.path
    if path.is_dir():
        paths = sorted(item for item in path.rglob("*") if item.is_file() and item.suffix.lower() in INPUT_SUFFIXES)
    else:
        paths = [path]
    records = [inventory(item) for item in paths]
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
            member = f' [{record["archive_member"]}]' if "archive_member" in record else ""
            print(f'{record["path"]}{member} | {record["game"]} ({record["disc_id"]}) | {check}')
    return 0 if records and all(record["status"] != "error" for record in records) else 1


if __name__ == "__main__":
    raise SystemExit(main())
