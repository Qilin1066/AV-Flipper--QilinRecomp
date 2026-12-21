"""Check a disconnected GameCube SI transfer through the native DOL suite."""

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
        0x3C80CC00,  # lis r4,0xCC00 (SI base page)
        0x3D00CC00,  # lis r8,0xCC00 (PI base page)
        0x3D20A15E,  # lis r9,0xA15E
        0x6129C043,  # ori r9,r9,0xC043 (original command RAM value)
        0x91246480,  # stw r9,0x6480(r4) (SI command RAM)
        0x80C46480,  # lwz r6,0x6480(r4)
    ]
    failures = []

    def require(compare: int) -> None:
        words.append(compare)
        failures.append(len(words))
        words.append(0x40820000)  # bne failure

    require(0x7C064800)  # cmpw r6,r9
    words.extend((
        0x3CA04003,  # lis r5,0x4003 (TC mask and output length 3)
        0x60A50705,  # ori r5,r5,0x0705 (input length 7, channel 2, TSTART)
        0x90A46434,  # stw r5,0x6434(r4) (SI COMCSR)
        0x80C46434,  # lwz r6,0x6434(r4)
    ))
    require(0x7C062800)  # cmpw r6,r5 (busy immediately, no completion or error)
    words.extend((0x80C83000, 0x70C70008))  # lwz r6,PI cause(r8); andi. r7,r6,8
    require(0x2C070000)  # cmpwi r7,0 (no SI interrupt while busy)

    words.extend((0x39407FFF, 0x7D4903A6))  # li r10,32767; mtctr r10
    poll = len(words)
    words.extend((
        0x80C46434,  # lwz r6,0x6434(r4)
        0x70C70001,  # andi. r7,r6,1 (TSTART)
        0x4182000C,  # beq complete
    ))
    words.append(0x42000000 | (4 * (poll - len(words)) & 0xFFFC))  # bdnz poll
    failures.append(len(words))
    words.append(0x48000000)  # b failure on polling exhaustion

    words.extend((0x3CA0E003, 0x60A50704))  # TC, TC mask, and COMERR, with TSTART clear
    require(0x7C062800)  # cmpw r6,r5
    words.append(0x80C46438)  # lwz r6,0x6438(r4) (SI status)
    require(0x2C060800)  # cmpwi r6,0x0800 (NOREP only for channel 2)
    words.extend((0x80C83000, 0x70C70008))  # lwz r6,PI cause(r8); andi. r7,r6,8
    require(0x2C070008)  # cmpwi r7,8
    words.append(0x80C46480)  # lwz r6,0x6480(r4)
    require(0x7C064800)  # cmpw r6,r9 (retained after timeout)

    words.extend((
        0x3CA0C003,  # lis r5,0xC003 (acknowledge TC while preserving TC mask)
        0x60A50704,  # ori r5,r5,0x0704 (preserve transfer configuration)
        0x90A46434,  # stw r5,0x6434(r4)
        0x80C46434,  # lwz r6,0x6434(r4)
        0x3CA06003,  # Expected: TC mask and COMERR, TC cleared.
        0x60A50704,
    ))
    require(0x7C062800)  # cmpw r6,r5
    words.extend((0x80C83000, 0x70C70008))  # lwz r6,PI cause(r8); andi. r7,r6,8
    require(0x2C070000)  # cmpwi r7,0
    words.append(0x4E800020)  # blr
    failure = len(words)
    words.extend((0x7FE00008, 0x4E800020))  # tw 31,r0,r0; blr
    for branch in failures:
        words[branch] |= 4 * (failure - branch)
    return tuple(words)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qilin", default="qilin")
    parser.add_argument("--runtime-include", type=Path, required=True)
    args = parser.parse_args()

    local = TOOLS.parent / "build" / "local-recomp"
    local.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix="si-fixture-", dir=local) as temporary:
        directory = Path(temporary)
        source = directory / "disconnected.dol"
        write_smoke_dol(source, program())
        name = f"disconnected-si-{directory.name.rsplit('-', 1)[-1]}"
        result = subprocess.run([
            sys.executable, str(TOOLS / "recompile.py"), "suite", f"{name}={source}",
            "--qilin", args.qilin, "--runtime-include", str(args.runtime_include),
            "--checked-code", "--disconnected-controllers", "--files", "1", "--compact",
            "--config", "Release", "--parallel", "1", "--jobs", "1",
        ], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding="utf-8", errors="replace")
    print(result.stdout, end="")
    returned = any(line.startswith(f"{name}: entry returned [") for line in result.stdout.splitlines())
    if result.returncode or not returned:
        return 1
    print("Disconnected SI timeout, command RAM retention, and PI interrupt acknowledgment passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
