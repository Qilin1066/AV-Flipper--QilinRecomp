#!/usr/bin/env python3
"""Every function the runtime replaces, against each game's description, without a disc.

For each `Native` in flipper/src/*.cpp and each game: its place is in the game's table
(recomp/src/builds_<id>.inc) or in its list of what the program doesn't contain
(not_linked_<id>.inc), and where it is in the table the game's plan (data/<ID>/plan.tsv)
replaces or wraps it. Anything else stops the game at its start (flipper/src/build.hpp,
qilin::rt::provide); here every such name is listed at once.

A place of a game's own code (game_*) may be absent: what needs it is off in that game.
"""
import re
import sys
from pathlib import Path

GAMES = ("GMBE8P", "GM2E8P", "GFZE01", "GFZJ8P")
root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2]


def natives():
    found = {}  # place: (file, whether only some regions' SDKs have it)
    for path in sorted((root / "flipper/src").glob("*.cpp")):
        text = path.read_text(encoding="utf-8")
        for table in re.finditer(r"\bNative (\w+)\[\]\s*=\s*\{(.*?)\n\s*\};", text, re.S):
            for row in re.finditer(r'^\s*\{"(\w+)",([^\n]*)', table[2], re.M):
                found[row[1]] = (path.name, bool(re.search(r",\s*true\s*\}", row[2])))
    return found


def plan_rows(game):
    rows = []
    for line in (root / f"data/{game}/plan.tsv").read_text(encoding="utf-8").splitlines():
        cells = line.split("\t")
        if len(cells) >= 3 and re.fullmatch(r"[0-9A-Fa-f]{8}", cells[0]):
            rows.append((int(cells[0], 16), int(cells[1], 16), cells[2]))
    return rows


def main():
    replaced = natives()
    failures = []
    if len(replaced) < 100:
        failures.append(f"only {len(replaced)} replacements found in flipper/src: their tables aren't written as this test reads them")
    for game in GAMES:
        table = (root / f"recomp/src/builds_{game.lower()}.inc").read_text(encoding="utf-8")
        places = {m[1]: int(m[2], 16) for m in re.finditer(r'\{"([^"]+)",\s*0x([0-9A-Fa-f]+)u', table)}
        listed = (root / f"recomp/src/not_linked_{game.lower()}.inc").read_text(encoding="utf-8")
        not_linked = set(re.findall(r'^\s*"([^"]+)"', listed, re.M))
        rows = plan_rows(game)
        for name, (file, some_regions) in replaced.items():
            if name not in places:
                if name not in not_linked and not name.startswith("game_") and not some_regions:
                    failures.append(f"{game}: {name} ({file}) is neither a place nor listed as not linked")
                continue
            covering = [(end - start, plan) for start, end, plan in rows if start <= places[name] < end]
            plan = min(covering)[1] if covering else "nothing"
            if plan not in ("replace", "wrap"):
                failures.append(f"{game}: {name} ({file}) at {places[name]:08X}: the plan says {plan}, not replace or wrap")
    # What a build described by its likeness may do without (region_needs.hpp): places a game has, each once for a
    # game, and none the runtime can't start without.
    needs = (root / "recomp/src/region_needs.hpp").read_text(encoding="utf-8")
    rows = re.findall(r'^    \{"(\w+)", (kStops|kSave|kLifted), (?:true|false), ("[^"]*"|k\w+), "[^"]+"\},$', needs, re.M)
    may_miss = {name: kind for name, kind, _ in rows}
    if len(rows) < 100 or len(may_miss) != len(rows):
        failures.append(f"region_needs.hpp: {len(rows)} rows of {len(may_miss)} places are read: one is there twice, or isn't written as the others")
    tables = "".join(path.read_text(encoding="utf-8") for path in (root / "recomp/src").glob("builds_g*.inc"))
    failures += [f"region_needs.hpp: no game has {name}" for name in may_miss if f'"{name}"' not in tables]
    for path in sorted((root / "flipper").glob("**/*.cpp")):
        if path.parent.name == "tests":
            continue
        for name in re.findall(r'build::(?:at|Data)\b[^"()]*\(\s*"(\w+)"|build::Data \w+\{"(\w+)"', path.read_text(encoding="utf-8")):
            if (name[0] or name[1]) in may_miss:
                failures.append(f"region_needs.hpp: {path.name} can't do without {name[0] or name[1]}")
    failures += [f"region_needs.hpp: {name} is the card's and isn't stopped" for name, kind in may_miss.items() if "CARD" in name and kind == "kLifted"]
    for failure in failures:
        print("FAIL", failure)
    if not failures:
        print(f"{len(replaced)} replacements described for {len(GAMES)} games")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
