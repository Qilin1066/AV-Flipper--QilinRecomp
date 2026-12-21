"""Run local Qilin DOL diagnostics and a synthetic ahead-of-time smoke test."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib


SMOKE_ENTRY = 0x80003100
SMOKE_DATA = 0x80003200
ARITHMETIC_WORDS = (0x38630007, 0x1C630003, 0x4E800020)  # addi, mulli, blr
ARITHMETIC_SOURCE = """\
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


CONTROL_FLOW_WORDS = (
    0x38800000,  # li r4,0
    0x2C030000,  # cmpwi r3,0
    0x40810014,  # ble done
    0x7C841A14,  # loop: add r4,r4,r3
    0x3863FFFF,  # addi r3,r3,-1
    0x2C030000,  # cmpwi r3,0
    0x4181FFF4,  # bgt loop
    0x7C832378,  # done: mr r3,r4
    0x7CA802A6,  # mflr r5
    0x4800000D,  # bl helper
    0x7CA803A6,  # mtlr r5
    0x4E800020,  # blr
    0x38630002,  # helper: addi r3,r3,2
    0x4E800020,  # blr
)
MEMORY_WORDS = (
    0x80830000,  # lwz r4,0(r3)
    0x90830010,  # stw r4,16(r3)
    0xA0A30004,  # lhz r5,4(r3)
    0x88C30006,  # lbz r6,6(r3)
    0x7C842A14,  # add r4,r4,r5
    0x7C843214,  # add r4,r4,r6
    0x90830008,  # stw r4,8(r3)
    0xB083000C,  # sth r4,12(r3)
    0x9883000E,  # stb r4,14(r3)
    0x7C832378,  # mr r3,r4
    0x4E800020,  # blr
)
CONTROL_FLOW_SOURCE = """\
#include "functions.hpp"
#include <cstdint>
#include <initializer_list>

int main() {
    using namespace qilin;
    if (gen::kFunctionCount != 2 || gen::kFunctions[0].address != 0x80003100u ||
        gen::kFunctions[1].address != 0x80003130u)
        return 1;

    constexpr std::uint32_t caller = 0x80000100u;
    for (std::int32_t input : {-2147483647 - 1, -1, 0, 1, 2, 127, 100000}) {
        const std::uint64_t count = input > 0 ? input : 0;
        const auto expected = static_cast<std::uint32_t>(count * (count + 1) / 2 + 2);
        rt::Cpu cpu{};
        cpu.r[3] = static_cast<std::uint32_t>(input);
        cpu.lr = caller;
        gen::kFunctions[0].fn(cpu);
        if (cpu.r[3] != expected || cpu.lr != caller)
            return 2;
    }
}
"""


def run(command, **options):
    return subprocess.run(command, check=True, **options)


def write_smoke_dol(path: Path, words: tuple[int, ...], *, data: bytes = b"", bss_size: int = 0) -> None:
    text = struct.pack(f">{len(words)}I", *words)
    header = bytearray(0x100)
    struct.pack_into(">I", header, 0x00, len(header))
    struct.pack_into(">I", header, 0x48, SMOKE_ENTRY)
    struct.pack_into(">I", header, 0x90, len(text))
    if data:
        struct.pack_into(">I", header, 0x1C, len(header) + len(text))
        struct.pack_into(">I", header, 0x64, SMOKE_DATA)
        struct.pack_into(">I", header, 0xAC, len(data))
    if bss_size:
        struct.pack_into(">II", header, 0xD8, SMOKE_DATA + len(data), bss_size)
    struct.pack_into(">I", header, 0xE0, SMOKE_ENTRY)
    path.write_bytes(header + text + data)


def compile_smoke_fixture(args, work: Path, runtime: Path, name: str,
                          words: tuple[int, ...], harness: str | Path,
                          extra_sources: tuple[Path, ...] = (), *,
                          data: bytes = b"", bss_size: int = 0) -> Path:
    work.mkdir()
    print(f"Synthetic PowerPC fixture: {name}", flush=True)
    dol = work / "smoke.dol"
    write_smoke_dol(dol, words, data=data, bss_size=bss_size)
    if data:
        # Embed the exact DOL in this test harness without passing a path through argv.
        values = ", ".join(f"std::byte{{{byte}}}" for byte in dol.read_bytes())
        (work / "fixture_dol.hpp").write_text(
            f"#include <cstddef>\nconstexpr std::byte fixture_dol[] = {{{values}}};\n",
            encoding="ascii",
        )
    if args.loader:
        run([args.loader, dol])
    run([args.qilin, "coverage", dol])
    generated = work / "generated"
    run([args.qilin, "lift", dol, "-o", generated, "--files", "1"])
    if (generated / "unlifted.txt").read_text(encoding="utf-8").strip():
        raise ValueError("Qilin reported stubs in the synthetic program.")

    if isinstance(harness, Path):
        source = harness
    else:
        source = work / "smoke.cpp"
        source.write_text(harness, encoding="utf-8")
    project_source = Path(__file__).resolve().parents[1] / "src"
    binary = work / ("smoke.exe" if sys.platform == "win32" else "smoke")
    run([
        args.cxx, *args.cxx_arg, "-std=c++23", "-O2",
        "-I", runtime, "-I", generated, "-I", project_source, "-I", work,
        source, *extra_sources, *sorted(generated.glob("*.cpp")), "-o", binary,
    ])
    return binary


def runtime_headers(path: Path) -> Path:
    runtime = path.resolve()
    if not (runtime / "qilin" / "rt" / "system.hpp").is_file():
        raise ValueError(f"{runtime} must contain qilin/rt/system.hpp from your Qilin checkout.")
    return runtime


def compile_memory_demo(args, work: Path, runtime: Path) -> Path:
    root = Path(__file__).resolve().parents[1]
    return compile_smoke_fixture(
        args, work / "guest-memory", runtime, "guest memory", MEMORY_WORDS,
        root / "tests" / "fixtures" / "guest_memory_smoke.cpp",
        (root / "src" / "dol.cpp", root / "src" / "guest_memory.cpp", root / "src" / "guest_bus.cpp"),
        data=bytes.fromhex("40 20 A0 FF 56 78 FF CC"), bss_size=12,
    )


def demo_output(binary: Path, *, trace: bool = False) -> tuple[list[str], list[dict]]:
    command = [binary, "--trace"] if trace else [binary]
    lines = run(command, timeout=10, stdout=subprocess.PIPE, text=True).stdout.splitlines()
    if len(lines) != (2 if trace else 1):
        raise ValueError("Unexpected native demo output. Rebuild the demo to use tracing.")
    colors = lines[0].split()
    if len(colors) != 2 or any(re.fullmatch(r"[0-9a-fA-F]{8}", color) is None for color in colors):
        raise ValueError("The guest memory fixture did not produce two RGBA colors.")
    events = json.loads(lines[1]) if trace else []
    if not isinstance(events, list) or not all(isinstance(event, dict) for event in events):
        raise ValueError("The guest memory fixture did not produce a trace of bus events.")
    return colors, events


def render_demo(vulkan: str, colors: list[str], frame: Path | None = None) -> None:
    print(f"Rendering guest-produced RGBA colors {colors[0]} and {colors[1]}.", flush=True)
    command = [vulkan, "--self-test-colors", *colors]
    if frame is not None:
        command.extend(["--output", str(frame)])
    run(command, timeout=30)


def smoke(args, work: Path) -> int:
    runtime = runtime_headers(args.runtime_include)

    arithmetic = compile_smoke_fixture(args, work / "arithmetic", runtime, "arithmetic",
                                       ARITHMETIC_WORDS, ARITHMETIC_SOURCE)
    run([arithmetic], timeout=10)
    control_flow = compile_smoke_fixture(args, work / "control-flow", runtime, "control flow",
                                         CONTROL_FLOW_WORDS, CONTROL_FLOW_SOURCE)
    run([control_flow], timeout=10)
    colors, _ = demo_output(compile_memory_demo(args, work, runtime))
    print("All three synthetic PowerPC DOLs lifted, compiled as C++23 and executed.")
    if args.vulkan:
        render_demo(args.vulkan, colors)
    return 0


def build_demo(args, work: Path) -> int:
    if args.output.exists():
        raise FileExistsError(f"Demo output already exists: {args.output}")
    binary = compile_memory_demo(args, work, runtime_headers(args.runtime_include))
    demo_output(binary)
    source_mode = binary.stat().st_mode
    with binary.open("rb") as source, args.output.open("xb") as destination:
        try:
            shutil.copyfileobj(source, destination)
            destination.flush()
            args.output.chmod(source_mode)
        except OSError:
            destination.close()
            args.output.unlink()
            raise
    print(f"Built and verified native demo at {args.output}.")
    return 0


def run_demo(args) -> int:
    if args.trace is not None:
        if args.trace.exists():
            raise FileExistsError(f"Trace output already exists: {args.trace}")
        if args.output is not None and args.trace.resolve() == args.output.resolve():
            raise ValueError("Choose separate paths for the trace and frame.")
    colors, events = demo_output(args.binary.resolve(strict=True), trace=args.trace is not None)
    render_demo(args.vulkan, colors, args.output)
    if args.trace is not None:
        with args.trace.open("x", encoding="utf-8", newline="\n") as stream:
            json.dump(events, stream, indent=2)
            stream.write("\n")
        print(f"Saved {len(events)} guest bus events to {args.trace}.")
    return 0


def prepare_dol(args, work: Path) -> Path:
    from media import convert_gamecube_iso, inventory, read_gamecube_dol, staged_image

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
        if args.dolphin_tool:
            iso = convert_gamecube_iso(source, work, args.dolphin_tool)
            dol.write_bytes(read_gamecube_dol(iso))
        elif args.disc_tool:
            run([args.disc_tool, "dol", staged_image(source, work), dol])
        else:
            raise ValueError("Pass --dolphin-tool or --disc-tool to read compressed images.")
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


def add_build_options(parser: argparse.ArgumentParser) -> None:
    parser.add_argument("--runtime-include", type=Path, required=True, help="Qilin runtime/include directory")
    parser.add_argument("--loader", help="validate the input fixtures with av-flipper-dol before lifting")
    parser.add_argument("--cxx", default="c++", help="GCC- or Clang-compatible C++ compiler")
    parser.add_argument("--cxx-arg", action="append", default=[], help="argument before compiler flags, repeatable")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qilin", default="qilin", help="path to the external Qilin executable")
    commands = parser.add_subparsers(dest="command", required=True)
    inspect = commands.add_parser("coverage", help="classify the executable's text words")
    inspect.add_argument("input", type=Path, help="DOL, ISO, GCM, RVZ, WIA, or single-image ZIP")
    readers = inspect.add_mutually_exclusive_group()
    readers.add_argument("--disc-tool", help="path to RVZ/WIA-capable qilin-disc")
    readers.add_argument("--dolphin-tool", help="path to DolphinTool for RVZ and WIA")
    inspect.add_argument("--list", action="store_true", help="also list unclassified ranges")
    verify = commands.add_parser("smoke", help="lift, compile and run original synthetic fixtures")
    add_build_options(verify)
    verify.add_argument("--vulkan", help="verify a Vulkan frame using colors produced by the guest")
    build = commands.add_parser("build-demo", help="build the original guest-memory demo as a native binary")
    add_build_options(build)
    build.add_argument("output", type=Path, help="path for the new executable")
    play = commands.add_parser("run-demo", help="render from a previously built native demo")
    play.add_argument("binary", type=Path, help="path to the native demo")
    play.add_argument("--vulkan", required=True, help="path to av-flipper-vulkan")
    play.add_argument("--output", type=Path, help="optional PPM path for the verified frame")
    play.add_argument("--trace", type=Path, help="optional JSON path for completed guest bus accesses")
    args = parser.parse_args()

    try:
        if args.command == "run-demo":
            return run_demo(args)
        run([args.qilin, "--version"])
        with tempfile.TemporaryDirectory(prefix="av-flipper-aot-") as temporary:
            return {"smoke": smoke, "coverage": coverage, "build-demo": build_demo}[args.command](
                args, Path(temporary)
            )
    except subprocess.CalledProcessError as error:
        print(f"AOT command failed with exit code {error.returncode}: {error.cmd[0]}", file=sys.stderr)
        return 1
    except (OSError, ValueError, RuntimeError, EOFError, zipfile.BadZipFile,
            zlib.error, subprocess.TimeoutExpired) as error:
        print(f"AOT error: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
