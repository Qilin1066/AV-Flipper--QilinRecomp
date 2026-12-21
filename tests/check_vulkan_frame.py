"""Verify Vulkan frame export and preservation of an existing output."""

import argparse
from pathlib import Path
import subprocess
import tempfile


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("probe", type=Path)
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="av-flipper-frame-") as directory:
        output = Path(directory) / "verified frame.ppm"
        command = [args.probe, "--self-test-colors", "1175C389", "E63A20A7", "--output", output]
        first = subprocess.run(command, check=False, timeout=30)
        if first.returncode:
            return first.returncode

        expected = b"P6\n4 4\n255\n" + b"".join(
            bytes.fromhex("E63A20" if x + y <= 2 else "1175C3")
            for y in range(4)
            for x in range(4)
        )
        if output.read_bytes() != expected:
            raise ValueError("The PPM does not contain the expected rendered pixels.")

        existing = b"keep this file"
        output.write_bytes(existing)
        second = subprocess.run(command, check=False, timeout=30, capture_output=True)
        if second.returncode != 1 or output.read_bytes() != existing:
            raise ValueError("Frame export did not preserve an existing file.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
