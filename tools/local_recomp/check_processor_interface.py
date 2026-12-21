"""Check the native entry probe's optional Processor Interface with original DOLs."""

import argparse
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
from aot import write_smoke_dol


MASK = 0xCC003004
UNMAPPED = 0xCC00300C
MASK_VALUE = 0x0524
BLR = 0x4E800020
MASK_ROUND_TRIP = (
    0x3C800000 | (MASK >> 16),  # lis r4,PI mask register@h
    0x60840000 | (MASK & 0xFFFF),  # ori r4,r4,PI mask register@l
    0x38A00000 | MASK_VALUE,  # li r5,0x0524
    0x90A40000,  # stw r5,0(r4)
    0x80C40000,  # lwz r6,0(r4)
    0x7C053000,  # cmpw r5,r6
)
UNMAPPED_READ = (
    0x38840000 | (UNMAPPED - MASK),  # addi r4,r4,8 (unmapped PI FIFO pointer register)
    0x80640000,  # lwz r3,0(r4)
)


def program(rejected: bool) -> tuple[int, ...]:
    after_comparison = UNMAPPED_READ if rejected else ()
    # bne skips the remaining guest operations and returns a distinct trap
    # if the mask read did not equal the value just written.
    branch_to_failure = 0x40820000 | (4 * (len(after_comparison) + 2))
    return (*MASK_ROUND_TRIP, branch_to_failure, *after_comparison, BLR, 0x7FE00008, BLR)


def check_case(output: str, name: str, rejected: bool) -> None:
    prefix = f"{name}: "
    summaries = [line for line in output.splitlines() if line.startswith(prefix)]
    if len(summaries) != 1:
        raise RuntimeError(f"{name} did not produce exactly one suite summary.")
    status, separator, log = summaries[0][len(prefix):].rpartition(" [")
    if not separator or not log.endswith("]"):
        raise RuntimeError(f"{name} did not report a suite log.")
    log_path = Path(log[:-1])
    details = log_path.read_text(encoding="utf-8", errors="replace")
    returned = "Translated entry returned." in details
    if not rejected:
        if status != "entry returned" or not returned:
            raise RuntimeError(f"{name} did not return after reading back the PI mask. See {log_path}")
        return

    trap = f"guest trap at {UNMAPPED:08X}: data MMIO read rejected"
    if not status.startswith("probe exited ") or returned or trap not in details:
        raise RuntimeError(f"{name} did not trap on the unmapped PI read at {UNMAPPED:08X}. See {log_path}")

def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qilin", default="qilin")
    parser.add_argument("--runtime-include", type=Path, required=True)
    args = parser.parse_args()
    command = [
        sys.executable, str(TOOLS / "recompile.py"), "suite",
        "--checked-code", "--processor-interface",
        "--qilin", args.qilin, "--runtime-include", str(args.runtime_include),
        "--files", "1", "--config", "Release", "--parallel", "1", "--jobs", "1",
    ]
    with TemporaryDirectory(prefix="av-flipper-pi-") as temporary:
        directory = Path(temporary)
        expectations = []
        for scenario, rejected in (("mask", False), ("unmapped", True)):
            name = f"pi-{directory.name.rsplit('-', 1)[-1]}-{scenario}"
            path = directory / f"{scenario}.dol"
            write_smoke_dol(path, program(rejected))
            command.append(f"{name}={path}")
            expectations.append((name, rejected))
        result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True, encoding="utf-8", errors="replace", check=False)
    print(result.stdout, end="")
    try:
        for name, rejected in expectations:
            check_case(result.stdout, name, rejected)
        if result.returncode != 1:
            raise RuntimeError(f"The suite reported status {result.returncode}; expected 1 for the unmapped probe.")
    except (OSError, RuntimeError) as error:
        print(f"Processor Interface integration failed. {error}", file=sys.stderr)
        return 1
    print("Processor Interface suite passed both synthetic DOL cases.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
