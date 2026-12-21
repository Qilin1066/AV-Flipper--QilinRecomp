"""Build and inspect native AOT translations from local GameCube-format DOLs."""

import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory, mkdtemp

from aot import prepare_dol, run, runtime_headers
from media import validate_dol


ROOT = Path(__file__).resolve().parents[1]
LOCAL = ROOT / "build" / "local-recomp"


def case_name(value: str) -> str:
    if re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_-]{0,63}", value) is None:
        raise argparse.ArgumentTypeError("Use letters, digits, underscores, or hyphens for the build name.")
    return value


def prepare(args) -> int:
    LOCAL.mkdir(parents=True, exist_ok=True)
    case = LOCAL / args.name
    if case.exists():
        raise FileExistsError(f"Local build already exists: {case}")
    executable = shutil.which(args.qilin)
    if executable is None:
        raise FileNotFoundError(f"Could not find the recompiler: {args.qilin}")
    tool = run([executable, "--version"], capture_output=True, text=True).stdout.strip()
    with Path(executable).open("rb") as source:
        tool_digest = hashlib.file_digest(source, "sha256").hexdigest()
    with TemporaryDirectory(prefix=".prepare-", dir=LOCAL) as directory:
        work = Path(directory)
        output = work / "output"
        output.mkdir()
        dol = prepare_dol(args, work)
        with dol.open("rb") as source:
            layout = validate_dol(source, dol.stat().st_size)
            source.seek(0)
            image = source.read(layout.size)
        if len(image) != layout.size:
            raise ValueError("The local DOL changed while it was being read.")
        local_dol = output / "main.dol"
        local_dol.write_bytes(image)
        generated = output / "generated"
        command = [executable, "lift", local_dol, "-o", generated, "--files", str(args.files)]
        if args.l2_timing:
            command.append("--l2-timing")
        result = subprocess.run(command, capture_output=True, text=True, check=False)
        log = result.stdout + result.stderr
        print(log, end="", flush=True)
        result.check_returncode()
        if not (generated / "functions.hpp").is_file() or not any(generated.glob("*.cpp")):
            raise ValueError("Qilin did not emit a complete C++ source catalog.")
        manifest = {
            "input": str(args.input.resolve()),
            "dol_sha256": hashlib.sha256(image).hexdigest(),
            "dol_size": len(image),
            "entry_point": f"0x{layout.entry_point:08X}",
            "recompiler": tool,
            "recompiler_sha256": tool_digest,
            "l2_timing": args.l2_timing,
        }
        (output / "build.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
        (output / "lift.log").write_text(log, encoding="utf-8")
        output.rename(case)
    print(f"Generated local C++ in {case}.")
    return 0


def build(args) -> int:
    case = LOCAL / args.name
    manifest = verify_input(case)
    runtime = runtime_headers(args.runtime_include).parent
    native = case / "native"
    with TemporaryDirectory(prefix=".cmake-", dir=case) as scratch:
        environment = dict(os.environ, TMP=scratch, TEMP=scratch, TMPDIR=scratch)
        if sys.platform == "win32":
            environment["MSBUILDDISABLENODEREUSE"] = "1"
        run([
            "cmake", "-S", ROOT / "tools" / "local_recomp", "-B", native,
            f"-DAV_FLIPPER_GENERATED={(case / 'generated').as_posix()}",
            f"-DAV_FLIPPER_QILIN_RUNTIME={runtime.as_posix()}",
            f"-DAV_FLIPPER_COMPILER_JOBS={args.jobs}",
            f"-DAV_FLIPPER_COMPACT_TRANSLATION={'ON' if args.compact else 'OFF'}",
            f"-DCMAKE_BUILD_TYPE={args.config}",
        ], env=environment)
        run(["cmake", "--build", native, "--config", args.config, "--parallel", str(args.jobs)], env=environment)
    check = find_binary(native, args.config, "av-flipper-link-check")
    run([check, manifest["entry_point"]])
    return 0


def verify_input(case: Path) -> dict:
    manifest = json.loads((case / "build.json").read_text(encoding="utf-8"))
    with (case / "main.dol").open("rb") as source:
        digest = hashlib.file_digest(source, "sha256").hexdigest()
    if digest != manifest["dol_sha256"]:
        raise ValueError(f"The DOL in {case.name} differs from the input used for translation.")
    return manifest


def find_binary(native: Path, config: str, name: str) -> Path:
    filename = name + (".exe" if sys.platform == "win32" else "")
    for directory in (native / config, native):
        binary = directory / filename
        if binary.is_file():
            return binary
    raise FileNotFoundError(f"Build {filename} in {native} first.")


def probe_flags(args) -> list[str]:
    flags = []
    if args.gamecube_video:
        flags.extend(["--gamecube-video", args.gamecube_video])
    if args.video_clock:
        flags.extend(["--video-clock", args.video_clock])
    for name in ("immutable_code", "checked_code", "data_cache", "l2_cache",
                 "processor_interface", "memory_interface", "dsp_control", "audio_control", "exi_control",
                 "serial_poll", "disconnected_controllers", "empty_serial_port"):
        if getattr(args, name):
            flags.append("--" + name.replace("_", "-"))
    return flags


def probe(args) -> int:
    if not math.isfinite(args.timeout) or args.timeout <= 0:
        raise ValueError("The entry probe timeout must be positive.")
    case = LOCAL / args.name
    verify_input(case)
    entry = find_binary(case / "native", args.config, "av-flipper-entry-probe")
    log = case / "probe.log"
    command = [entry, case / "main.dol", *probe_flags(args)]
    try:
        with log.open("wb") as output:
            return subprocess.run(
                command, check=False, timeout=args.timeout,
                cwd=case, stdout=output, stderr=subprocess.STDOUT,
            ).returncode
    finally:
        if log.is_file():
            with log.open("rb") as output:
                size = output.seek(0, 2)
                output.seek(max(0, size - 16 * 1024))
                print(output.read().decode("utf-8", "replace"), end="")
            print(f"Entry probe log saved to {log}.")


def suite_input(text: str) -> tuple[str, Path]:
    name, separator, path = text.partition("=")
    if not separator or not path:
        raise argparse.ArgumentTypeError("Specify each input as NAME=IMAGE.")
    return case_name(name), Path(path)


def run_case(args, case: tuple[str, Path], log_path: Path) -> str:
    name, image = case
    script = [sys.executable, Path(__file__).resolve()]
    prepare_command = ["prepare", name, image, "--qilin", args.qilin, "--files", str(args.files)]
    if (args.l2_timing or args.l2_cache or args.checked_code or
            args.disconnected_controllers or args.empty_serial_port):
        prepare_command.append("--l2-timing")
    if args.disc_tool:
        prepare_command.extend(["--disc-tool", args.disc_tool])
    if args.dolphin_tool:
        prepare_command.extend(["--dolphin-tool", args.dolphin_tool])
    probe_command = ["probe", name, "--config", args.config, "--timeout", str(args.timeout), *probe_flags(args)]
    build_command = ["build", name, "--runtime-include", args.runtime_include, "--config", args.config,
                     "--jobs", str(args.jobs)]
    if args.compact:
        build_command.append("--compact")
    commands = (prepare_command, build_command, probe_command)
    with log_path.open("xb") as log:
        for command in commands:
            log.write(f"\n-- {command[0]} {name} --\n".encode("utf-8"))
            log.flush()
            result = subprocess.run(script + command, stdout=log, stderr=subprocess.STDOUT, check=False)
            if result.returncode:
                return f"{command[0]} exited {result.returncode}"
    return ""


def suite(args) -> int:
    names = [name.casefold() for name, _ in args.inputs]
    if len(set(names)) != len(names):
        raise ValueError("Each case in a suite must have a different name.")
    if not math.isfinite(args.timeout) or args.timeout <= 0:
        raise ValueError("The entry probe timeout must be positive.")
    LOCAL.mkdir(parents=True, exist_ok=True)
    directory = Path(mkdtemp(prefix="suite-", dir=LOCAL))
    failed = False
    with ThreadPoolExecutor(max_workers=args.parallel) as workers:
        cases = {workers.submit(run_case, args, case, directory / f"{case[0]}.log"): case[0] for case in args.inputs}
        for task in as_completed(cases):
            name = cases[task]
            try:
                error = task.result()
            except OSError as problem:
                error = str(problem)
            failed |= bool(error)
            print(f"{name}: {error or 'entry returned'} [{directory / (name + '.log')}]", flush=True)
    return int(failed)


def add_prepare_options(parser: argparse.ArgumentParser) -> None:
    parser.add_argument("--qilin", default="qilin")
    readers = parser.add_mutually_exclusive_group()
    readers.add_argument("--disc-tool")
    readers.add_argument("--dolphin-tool")
    parser.add_argument("--files", type=int, default=48, choices=range(1, 129), metavar="1..128")
    parser.add_argument("--l2-timing", action="store_true", help="generate timed guest instruction-fetch hooks")


def add_build_options(parser: argparse.ArgumentParser) -> None:
    parser.add_argument("--runtime-include", type=Path, required=True)
    parser.add_argument("--config", default="Debug", choices=("Debug", "Release", "RelWithDebInfo"))
    parser.add_argument("--jobs", type=int, default=4, choices=range(1, 33), metavar="1..32")
    parser.add_argument("--compact", action="store_true", help="omit debug symbols for generated functions")


def add_probe_options(parser: argparse.ArgumentParser) -> None:
    parser.add_argument("--timeout", type=float, default=10)
    parser.add_argument("--gamecube-video", choices=("ntsc", "pal", "mpal"),
                        help="initialize documented retail GameCube low-memory values")
    text_guard = parser.add_mutually_exclusive_group()
    text_guard.add_argument("--immutable-code", action="store_true",
                            help="use the patched byte-range guard for translated DOL text")
    text_guard.add_argument("--checked-code", action="store_true",
                            help="attach L2 and verify every fetched instruction against its translation")
    parser.add_argument("--data-cache", action="store_true",
                        help="attach the serial Gekko data cache and require guarded translated code")
    parser.add_argument("--l2-cache", action="store_true",
                        help="attach the unified L2 cache with its modeled guest clock")
    parser.add_argument("--processor-interface", action="store_true",
                        help="map modeled GameCube Processor Interface registers")
    parser.add_argument("--memory-interface", action="store_true",
                        help="map modeled GameCube Memory Interface registers")
    parser.add_argument("--dsp-control", action="store_true",
                        help="map the interrupt controls for a halted GameCube DSP")
    parser.add_argument("--audio-control", action="store_true",
                        help="map the interrupt controls for a stopped GameCube audio stream")
    parser.add_argument("--exi-control", action="store_true",
                        help="map the interrupt controls for idle GameCube EXI channels")
    parser.add_argument("--empty-serial-port", action="store_true",
                        help="time EXI immediate transfers to an unpopulated Serial Port 1")
    parser.add_argument("--video-clock", choices=("27", "54"),
                        help="expose a read-only nominal VI clock in MHz")
    parser.add_argument("--serial-poll", action="store_true",
                        help="map idle SI timing and transfer-complete acknowledgment")
    parser.add_argument("--disconnected-controllers", action="store_true",
                        help="time SI command transfers with all four controller ports disconnected")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    stage = commands.add_parser("prepare", help="read a local DOL and translate it to C++")
    stage.add_argument("name", type=case_name)
    stage.add_argument("input", type=Path)
    add_prepare_options(stage)
    stage.set_defaults(handler=prepare)
    compile_parser = commands.add_parser("build", help="compile, link, and validate the generated function catalog")
    compile_parser.add_argument("name", type=case_name)
    add_build_options(compile_parser)
    compile_parser.set_defaults(handler=build)
    launch = commands.add_parser("probe", help="run the native DOL entry in a bounded diagnostic process")
    launch.add_argument("name", type=case_name)
    launch.add_argument("--config", default="Debug", choices=("Debug", "Release", "RelWithDebInfo"))
    add_probe_options(launch)
    launch.set_defaults(handler=probe)
    batch = commands.add_parser("suite", help="prepare, compile, and probe independent local builds")
    batch.add_argument("inputs", nargs="+", type=suite_input, metavar="NAME=IMAGE")
    add_prepare_options(batch)
    add_build_options(batch)
    add_probe_options(batch)
    batch.add_argument("--parallel", type=int, default=2, choices=range(1, 9), metavar="1..8")
    batch.set_defaults(handler=suite)
    args = parser.parse_args()

    try:
        return args.handler(args)
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        print(f"Local recompilation failed: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
