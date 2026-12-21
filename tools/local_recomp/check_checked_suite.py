"""Exercise checked instruction fetch and vector reporting through the native DOL suite."""

import argparse
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
from aot import SMOKE_ENTRY, write_smoke_dol


# Place the helper beyond the entry, in its own instruction cache line.
TARGET_INDEX = 32
TARGET = SMOKE_ENTRY + 4 * TARGET_INDEX
LI_R3 = 0x38600000
OLD_IMMEDIATE = 23
REPLACEMENT = LI_R3 | 42
BLR = 0x4E800020
NOP = 0x60000000
CACHE_ENABLE = (
    0x38600000,  # li r3,0
    0x6063C000,  # ori r3,r3,0xC000 (ICE and DCE)
    0x7C70FBA6,  # mtspr HID0,r3
    0x4C00012C,  # isync
)
VECTOR_WRITE = (
    *CACHE_ENABLE,
    0x3C808000,  # lis r4,0x8000
    0x60840C00,  # ori r4,r4,0x0C00
    0x3CA00102,  # lis r5,0x0102
    0x60A50304,  # ori r5,r5,0x0304
    0x90A40000,  # stw r5,0(r4)
    0x7C0020AC,  # dcbf 0,r4 (publish to backing; leave L2 disabled)
    0x7C0004AC,  # sync
    BLR,
)


def program(warm: bool, refetch: bool) -> tuple[int, ...]:
    words = [0x7CE802A6, *CACHE_ENABLE]  # mflr r7 (save entry caller)
    checks: list[int] = []

    def call_target() -> None:
        displacement = 4 * (TARGET_INDEX - len(words))
        words.append(0x48000001 | displacement)  # bl target

    def require_compare(compare: int) -> None:
        words.append(compare)
        checks.append(len(words))
        words.append(0x40820000)  # bne failure (patch displacement below)

    if warm:
        call_target()
        require_compare(0x2C030000 | OLD_IMMEDIATE)  # cmpwi r3,23

    words.extend((
        0x3C800000 | (TARGET >> 16),  # lis r4,target@h
        0x60840000 | (TARGET & 0xFFFF),  # ori r4,r4,target@l
        0x3CA00000 | (REPLACEMENT >> 16),  # lis r5,replacement@h
        0x60A50000 | (REPLACEMENT & 0xFFFF),  # ori r5,r5,replacement@l
        0x90A40000,  # stw r5,0(r4)
        0x7C0020AC,  # dcbf 0,r4 (publish to backing; leave L1-I intact)
        0x7C0004AC,  # sync
        0x80C40000,  # lwz r6,0(r4) (observe replacement via data access)
    ))
    require_compare(0x7C053000)  # cmpw r5,r6
    if warm:
        call_target()
        require_compare(0x2C030000 | OLD_IMMEDIATE)  # retained L1-I bytes

    if refetch:
        words.extend((0x7C0027AC, 0x7C0004AC, 0x4C00012C))  # icbi 0,r4; sync; isync
        call_target()

    words.extend((0x7CE803A6, BLR))  # mtlr r7; blr
    failure = len(words)
    words.extend((0x7FE00008, BLR))  # tw 31,r0,r0; blr
    for branch in checks:
        words[branch] |= 4 * (failure - branch)
    if len(words) > TARGET_INDEX:
        raise ValueError("The fixture entry overlaps its helper.")
    words.extend([NOP] * (TARGET_INDEX - len(words)))
    words.extend((LI_R3 | OLD_IMMEDIATE, BLR))
    return tuple(words)


def check_result(output: str, name: str, scenario: str, refetch: bool) -> None:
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
    mismatch = f"guest trap at {TARGET:08X}: fetched instruction differs from translated word"
    if refetch:
        if not status.startswith("probe exited ") or returned or mismatch not in details:
            raise RuntimeError(f"{name} did not trap on the changed instruction at {TARGET:08X}. See {log_path}")
    elif status != "entry returned" or not returned or mismatch in details:
        raise RuntimeError(f"{name} did not return cleanly. See {log_path}")
    if scenario == "vector-write" and (
        "physical MEM1 backing changed in 1 of 14 Gekko vector slots" not in details
        or not re.search(r"0x0C00 [^\r\n:]+: 4 bytes, offsets \[0x00, 0x04\)", details)
    ):
        raise RuntimeError(f"{name} did not report exactly four changed vector bytes at 0x0C00. See {log_path}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qilin", default="qilin")
    parser.add_argument("--runtime-include", type=Path, required=True)
    args = parser.parse_args()
    command = [
        sys.executable, str(TOOLS / "recompile.py"), "suite",
        "--checked-code", "--qilin", args.qilin, "--runtime-include", str(args.runtime_include),
        "--files", "1", "--config", "Release", "--parallel", "2", "--jobs", "2",
    ]
    cases = (
        ("write-only", program(False, False), False),
        ("cold-refetch", program(False, True), True),
        ("stale-hit", program(True, False), False),
        ("warm-refetch", program(True, True), True),
        ("vector-write", VECTOR_WRITE, False),
    )
    with TemporaryDirectory(prefix="av-flipper-checked-") as temporary:
        directory = Path(temporary)
        expectations = []
        for scenario, words, refetch in cases:
            name = f"checked-{directory.name.rsplit('-', 1)[-1]}-{scenario}"
            path = directory / f"{scenario}.dol"
            write_smoke_dol(path, words)
            command.append(f"{name}={path}")
            expectations.append((name, scenario, refetch))
        result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True, encoding="utf-8", errors="replace", check=False)
    print(result.stdout, end="")
    try:
        for name, scenario, refetch in expectations:
            check_result(result.stdout, name, scenario, refetch)
        if result.returncode != 1:
            raise RuntimeError(f"The suite reported status {result.returncode}; expected 1 for the two probes that trap.")
    except (OSError, RuntimeError) as error:
        print(f"Checked-code integration failed. {error}", file=sys.stderr)
        return 1
    print("Checked-code suite passed all five synthetic DOL cases.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
