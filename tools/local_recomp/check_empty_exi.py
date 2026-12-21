"""Check the empty EXI port and built-in device rejection with original DOLs."""

import argparse
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
from aot import write_smoke_dol


def program() -> tuple[int, ...]:
    words = [
        0x3C80CC00,  # lis r4,0xCC00 (EXI and PI page)
        0x38A00204,  # li r5,0x0204 (CS2, 1 MHz, TC mask)
        0x90A46800,  # stw r5,0x6800(r4) (EXI0 CSR)
        0x3CA0A15E,  # lis r5,0xA15E
        0x60A5C043,  # ori r5,r5,0xC043 (nonzero initial data)
        0x90A46810,  # stw r5,0x6810(r4) (EXI0 DATA)
        0x80C46810,  # lwz r6,0x6810(r4)
    ]
    failures = []

    def require(compare: int) -> None:
        words.append(compare)
        failures.append(len(words))
        words.append(0x40820000)  # bne failure

    require(0x7C062800)  # cmpw r6,r5
    words.extend((
        0x38A00031,  # li r5,0x31 (four-byte immediate read, TSTART)
        0x90A4680C,  # stw r5,0x680C(r4) (EXI0 CR)
        0x80C4680C,  # lwz r6,0x680C(r4)
    ))
    require(0x2C060031)  # cmpwi r6,0x31 (busy is observable)
    words.extend((0x80C43000, 0x70C70010))  # lwz r6,PI cause(r4); andi. r7,r6,0x10
    require(0x2C070000)  # cmpwi r7,0 (no interrupt while busy)

    words.extend((0x39402000, 0x7D4903A6))  # li r10,8192; mtctr r10
    poll = len(words)
    words.extend((
        0x80C4680C,  # lwz r6,0x680C(r4)
        0x70C70001,  # andi. r7,r6,1 (TSTART)
        0x4182000C,  # beq complete
    ))
    words.append(0x42000000 | (4 * (poll - len(words)) & 0xFFFC))  # bdnz poll
    failures.append(len(words))
    words.append(0x48000000)  # b failure on polling exhaustion

    require(0x2C060030)  # cmpwi r6,0x30 (TSTART cleared)
    words.append(0x80C46810)  # lwz r6,0x6810(r4) (DATA)
    require(0x2C060000)  # cmpwi r6,0 (empty-port profile)
    words.extend((0x80C46800, 0x70C7000C))  # lwz r6,EXI0 CSR(r4); andi. r7,r6,0x0C
    require(0x2C07000C)  # cmpwi r7,0x0C (TC latched, TC mask still set)
    words.extend((0x80C43000, 0x70C70010))  # lwz r6,PI cause(r4); andi. r7,r6,0x10
    require(0x2C070010)  # cmpwi r7,0x10 (EXI interrupt asserted)

    words.extend((
        0x38A0020C,  # li r5,0x020C (TC W1C, keep TC mask and CS2)
        0x90A46800,  # stw r5,0x6800(r4)
        0x80C46800,  # lwz r6,0x6800(r4)
        0x70C7000C,  # andi. r7,r6,0x0C
    ))
    require(0x2C070004)  # cmpwi r7,4 (mask still set and TC cleared)
    words.extend((0x80C43000, 0x70C70010))  # lwz r6,PI cause(r4); andi. r7,r6,0x10
    require(0x2C070000)  # cmpwi r7,0 (EXI interrupt deasserted)
    words.append(0x4E800020)  # blr
    failure = len(words)
    words.extend((0x7FE00008, 0x4E800020))  # tw 31,r0,r0; blr
    for branch in failures:
        words[branch] |= 4 * (failure - branch)
    return tuple(words)


BUILT_IN_SELECT = (
    0x3C80CC00,  # lis r4,0xCC00
    0x38A00104,  # li r5,0x0104 (CS1 and TC mask)
    0x90A46800,  # stw r5,0x6800(r4) (must reject built-in device selection)
    0x4E800020,  # blr
)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qilin", default="qilin")
    parser.add_argument("--runtime-include", type=Path, required=True)
    args = parser.parse_args()

    local = TOOLS.parent / "build" / "local-recomp"
    local.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix="exi-fixtures-", dir=local) as temporary:
        directory = Path(temporary)
        suffix = directory.name.rsplit("-", 1)[-1]
        positive = f"empty-exi-{suffix}"
        negative = f"builtin-exi-{suffix}"
        command = [
            sys.executable, str(TOOLS / "recompile.py"), "suite",
            "--qilin", args.qilin, "--runtime-include", str(args.runtime_include),
            "--checked-code", "--empty-serial-port", "--files", "1", "--compact",
            "--config", "Release", "--parallel", "1", "--jobs", "1",
        ]
        for name, words in ((positive, program()), (negative, BUILT_IN_SELECT)):
            source = directory / f"{name}.dol"
            write_smoke_dol(source, words)
            command.append(f"{name}={source}")
        result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True, encoding="utf-8", errors="replace")
    print(result.stdout, end="")
    lines = result.stdout.splitlines()
    returned = any(line.startswith(f"{positive}: entry returned [") for line in lines)
    rejected = next((line for line in lines if line.startswith(f"{negative}: probe exited ")), "")
    _, separator, log = rejected.rpartition(" [")
    if result.returncode != 1 or not returned or not separator or not log.endswith("]"):
        return 1
    details = Path(log[:-1]).read_text(encoding="utf-8", errors="replace")
    if "guest trap at CC006800: data MMIO write rejected" not in details:
        return 1
    print("Empty EXI transfer, PI interrupt acknowledgment, and built-in device rejection passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
