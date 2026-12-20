"""Run local Qilin DOL diagnostics and a synthetic ahead-of-time smoke test."""

import argparse
import hashlib
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib


SMOKE_ENTRY = 0x80003100
SMOKE_SOURCE = """\
#include "functions.hpp"
#include <cstdint>
#include <initializer_list>

int main() {
    using namespace qilin;
    if (gen::kFunctionCount != 1 || gen::kFunctions[0].address != 0x80003100u)
        return 1;

    for (std::uint32_t input : {0u, 11u, 0xfffffff9u, 0xffffffffu}) {
        rt::Cpu cpu{};
        cpu.r[3] = input;
        gen::kFunctions[0].fn(cpu);
        if (cpu.r[3] != (input + 7u) * 3u)
            return 2;
    }
}
"""


def run(command, **options):
    return subprocess.run(command, check=True, **options)


def write_smoke_dol(path: Path) -> None:
    # A single .text section with addi r3,r3,7; mulli r3,r3,3; blr.
    text = struct.pack(">3I", 0x38630007, 0x1C630003, 0x4E800020)
    header = bytearray(0x100)
    struct.pack_into(">I", header, 0x00, len(header))
    struct.pack_into(">I", header, 0x48, SMOKE_ENTRY)
    struct.pack_into(">I", header, 0x90, len(text))
    struct.pack_into(">I", header, 0xE0, SMOKE_ENTRY)
    path.write_bytes(header + text)


def smoke(args, work: Path) -> int:
    runtime = args.runtime_include.resolve()
    if not (runtime / "qilin" / "rt" / "system.hpp").is_file():
        raise ValueError(f"{runtime} must contain qilin/rt/system.hpp from your Qilin checkout.")

    dol = work / "smoke.dol"
    write_smoke_dol(dol)
    run([args.qilin, "coverage", dol])
    generated = work / "generated"
    run([args.qilin, "lift", dol, "-o", generated, "--files", "1"])
    if (generated / "unlifted.txt").read_text(encoding="utf-8").strip():
        raise ValueError("Qilin reported stubs in the synthetic program.")

    source = work / "smoke.cpp"
    source.write_text(SMOKE_SOURCE, encoding="utf-8")
    binary = work / ("smoke.exe" if sys.platform == "win32" else "smoke")
    run([
        args.cxx, *args.cxx_arg, "-std=c++23", "-O2",
        "-I", runtime, "-I", generated,
        source, *sorted(generated.glob("*.cpp")), "-o", binary,
    ])
    run([binary])
    print("Synthetic PowerPC DOL lifted, compiled as C++23 and executed.")
    return 0


def prepare_dol(args, work: Path) -> Path:
    from media import inventory, open_image, read_gamecube_dol

    source = args.input.resolve(strict=True)
    if source.suffix.lower() == ".dol":
        return source

    report = inventory(source)
    if report["status"] == "error":
        raise ValueError(report["error"])

    dol = work / "main.dol"
    if report["status"] == "dol_verified":
        dol.write_bytes(read_gamecube_dol(source))
    else:
        if report["platform"] != "GameCube":
            raise ValueError("Compressed images are supported for GameCube media.")
        if args.disc_tool is None:
            raise ValueError("Pass --disc-tool pointing to qilin-disc for compressed images.")
        image = source
        if source.suffix.lower() == ".zip":
            with open_image(source) as (stream, size, member):
                if size > shutil.disk_usage(work).free:
                    raise ValueError(f"ZIP member needs {size:,} bytes of temporary disk space.")
                image = work / f"disc{member.suffix.lower()}"
                with image.open("wb") as destination:
                    shutil.copyfileobj(stream, destination, length=1024 * 1024)
        run([args.disc_tool, "dol", image, dol])
    return dol


def coverage(args, work: Path) -> int:
    dol = prepare_dol(args, work)
    with dol.open("rb") as executable:
        digest = hashlib.file_digest(executable, "sha256").hexdigest()
    print(f"DOL SHA-256 {digest}", flush=True)
    command = [args.qilin, "coverage", dol]
    if args.list:
        command.append("--list")
    # Qilin uses 3 to signal unclassified text words. Pass that through.
    return subprocess.run(command, check=False).returncode


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qilin", default="qilin", help="path to the external Qilin executable")
    commands = parser.add_subparsers(dest="command", required=True)
    inspect = commands.add_parser("coverage", help="classify the executable's text words")
    inspect.add_argument("input", type=Path, help="DOL, ISO, GCM, RVZ, WIA, or single-image ZIP")
    inspect.add_argument("--disc-tool", help="path to qilin-disc, required for RVZ and WIA")
    inspect.add_argument("--list", action="store_true", help="also list unclassified ranges")
    verify = commands.add_parser("smoke", help="lift, compile and run an original synthetic fixture")
    verify.add_argument("--runtime-include", type=Path, required=True, help="Qilin runtime/include directory")
    verify.add_argument("--cxx", default="c++", help="GCC- or Clang-compatible C++ compiler")
    verify.add_argument("--cxx-arg", action="append", default=[], help="argument before compiler flags, repeatable")
    args = parser.parse_args()

    try:
        run([args.qilin, "--version"])
        with tempfile.TemporaryDirectory(prefix="av-flipper-aot-") as temporary:
            return (smoke if args.command == "smoke" else coverage)(args, Path(temporary))
    except subprocess.CalledProcessError as error:
        print(f"AOT command failed with exit code {error.returncode}: {error.cmd[0]}", file=sys.stderr)
        return 1
    except (OSError, ValueError, RuntimeError, EOFError, zipfile.BadZipFile, zlib.error) as error:
        print(f"AOT error: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
