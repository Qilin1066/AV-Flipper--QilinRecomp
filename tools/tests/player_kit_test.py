#!/usr/bin/env python3
"""The one download for the four games, without a build, game data or a device: games.sh's
descriptions, what the READMEs and the release's page say of each game's state, the packaging
scripts' syntax, and that every place naming the games agrees with games.sh.

  python3 tools/tests/player_kit_test.py      (needs a POSIX sh: Linux, macOS, Git Bash)
"""
import json
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
KIT = ROOT / "tools/player-kit"
SH = shutil.which("sh")
GAMES = {"supermonkeyball": ("Super Monkey Ball", "Super Monkey Ball (USA)", "GMBE8P", "QILIN_SMB_DISC"),
         "supermonkeyball2": ("Super Monkey Ball 2", "Super Monkey Ball 2 (USA)", "GM2E8P", "QILIN_SMB2_DISC"),
         "fzerogx": ("F-Zero GX", "F-Zero GX (USA)", "GFZE01", "QILIN_GX_DISC"),
         "fzeroax": ("F-Zero AX", "F-Zero AX (Japan)", "GFZJ8P", "QILIN_AX_DISC")}


def sh(script, *args):
    return subprocess.run([SH, "-eu", "-c", '. "$0/games.sh"; ' + script, KIT.as_posix(), *args],
                          capture_output=True, text=True, encoding="utf-8", check=True).stdout


def values(path):
    lines = path.read_text(encoding="utf-8").splitlines()
    return dict(line.split("=", 1) for line in lines if "=" in line)


# How each state is shown (games.sh's SHOWN_TITLE).
SHOWN = {"playable": "", "development": " (in development)", "blocked": " (in development, not buildable yet)"}


class PlayerKit(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = pathlib.Path(tempfile.mkdtemp(prefix="avf kit "))
        sh('write_game_txt "$1" .exe toolchain/bin/clang++.exe', cls.tmp.as_posix())
        cls.states = {g: sh('game_details "$1"; printf %s "$GAME_STATE"', g) for g in GAMES}

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def test_descriptions(self):
        base = values(self.tmp / "game.txt")
        self.assertEqual(base["games"], "; ".join(GAMES))
        self.assertEqual(base["input"], "either")
        self.assertEqual(base["input_extensions"], "iso;gcm;ciso;gcz;rvz;wia;zip;7z;tgc;gz;xz;zst;bz2;001;part1;z01")
        for game, (title, build, disc, _) in GAMES.items():
            v = values(self.tmp / "games" / (game + ".txt"))
            self.assertEqual((v["game"], v["exe"], v["build"], v["product"]), (game, game + ".exe", build, disc))
            self.assertEqual(v["title"], title + SHOWN[self.states[game]])
            self.assertEqual(v["step.1"], "{tool:qilin-disc} dol {input} main.dol")
            self.assertRegex(v["step.2"], r"^\{qilin\} lift main\.dol --out \{gen\} --plans \{kit\}/plans --files \d+ --rel-disc \{input\}$")
            self.assertEqual(v["step.3"], "{tool:qilin-dsp} lift main.dol --out {gen}/dsp_ucode.cpp")

    def test_the_file_types_the_readme_names_are_offered(self):
        line = next(l for l in (ROOT / "README.md").read_text(encoding="utf-8").splitlines() if l.startswith("- **File types:**"))
        promised = set(re.findall(r"`\.([a-z0-9]+)`", line))
        self.assertLessEqual({"iso", "7z", "part1", "z01"}, promised)
        self.assertEqual(promised - set(values(self.tmp / "game.txt")["input_extensions"].split(";")), set())
        for given in json.loads((ROOT / "recomplauncher.json").read_text(encoding="utf-8"))["inputs"]:
            offered = {e for f in given["formats"] for e in f.get("extensions", [])}
            if given["id"] in GAMES:
                self.assertEqual(promised - offered, set(), given["id"])

    def test_cmake_builds_the_same_games(self):
        cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
        for game, (_, build, disc, option) in GAMES.items():
            files = sh('game_details "$1"; printf %s "$LIFT_FILES"', game)
            self.assertRegex(cmake, rf'(?m)^avf_game\({game}\s+{disc}\s+{option}\s+{files}\s+"{re.escape(build)}"\)', game)

    def test_states_are_said_and_nothing_more(self):
        notes = subprocess.run([SH, (KIT / "release-notes.sh").as_posix(), "1.2.3"], capture_output=True, text=True,
                               encoding="utf-8", check=True).stdout
        texts = {"release-notes.sh": notes}
        for name in ("README.txt.in", "README-linux.txt.in", "README-macos.txt.in", "ios/README-ios.txt.in"):
            texts[name] = sh('fill "$1"', (KIT / name).as_posix())
            self.assertNotRegex(texts[name], r"@[A-Z_]+@", name)
        playable = [g for g, state in self.states.items() if state == "playable"]
        for name, text in texts.items():
            self.assertNotRegex(text, r"GEZ[EPJ]8P|Billy|reaches the start", name)
            if name.startswith("ios/"):
                continue
            self.assertEqual("All of the games are in development." in " ".join(text.split()), not playable, name)
            for game, (title, _, disc, _) in GAMES.items():
                self.assertIn(disc, text, name)
                self.assertIn(title + SHOWN[self.states[game]], text, name)
                self.assertEqual(self.states[game] == "blocked", title + " can't be built yet" in " ".join(text.split()), name)

    def test_no_dolphin_needed(self):
        for path in [KIT / n for n in ("README.txt.in", "README-linux.txt.in", "README-macos.txt.in", "release-notes.sh",
                                       "android/README.txt", "games.sh")] + [ROOT / "recomplauncher.json"]:
            self.assertNotIn("dolphin", path.read_text(encoding="utf-8").lower(), path.name)

    def test_shell_scripts_parse(self):
        for script in sorted(KIT.glob("*.sh")) + [ROOT / "avf.sh"]:
            shell = "bash" if "bash" in script.read_text(encoding="utf-8").splitlines()[0] else "sh"
            r = subprocess.run([shutil.which(shell), "-n", script.as_posix()], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, f"{script.name}: {r.stderr}")

    def test_kit_has_what_lifted_code_includes(self):
        # kit.cmake's headers are all the recompiler's output needs, and one that is missing is named.
        listed = re.search(r"foreach\(header IN ITEMS ([\w ]+)\)", (KIT / "kit.cmake").read_text(encoding="utf-8"))[1].split()
        check = [sys.executable, KIT / "check-kit-includes.py"]
        with tempfile.TemporaryDirectory(prefix="kit é ") as tmp:
            include = pathlib.Path(tmp)
            (include / "qilin/rt").mkdir(parents=True)
            for header in listed:
                shutil.copy(ROOT / f"runtime/include/qilin/rt/{header}.hpp", include / "qilin/rt")
            shutil.copy(ROOT / "host/src/dsp_core.hpp", include)
            r = subprocess.run([*check, include], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            (include / "qilin/rt/native_memory.hpp").unlink()
            r = subprocess.run([*check, include], capture_output=True, text=True)
            self.assertEqual(r.returncode, 1)
            self.assertIn("qilin/rt/native_memory.hpp", r.stderr)

    def test_source_builds_name_the_same_games(self):
        shell, power = (ROOT / "avf.sh").read_text(encoding="utf-8"), (ROOT / "tools/build-avf.ps1").read_text(encoding="utf-8")
        for game, (title, build, disc, option) in GAMES.items():
            self.assertIn(f'game={game}; title="{title}"; wanted="{build}"; disc_variable={option} ;;', shell)
            self.assertRegex(power, rf'"{game}"\s+= @{{ Title = "{re.escape(title)}"; Id = "{disc}"; Build = "{re.escape(build)}"; Variable = "{option}" }}')
            bat = (ROOT / f"Play {title}.bat").read_bytes()
            self.assertIn(f"-Game {game} -Play".encode(), bat)
        self.assertIn(b"-Pull -All", (ROOT / "Update.bat").read_bytes())

    def test_recomplauncher(self):
        d = json.loads((ROOT / "recomplauncher.json").read_text(encoding="utf-8"))
        self.assertEqual([g["id"] for g in d["games"]], list(GAMES))
        self.assertEqual({i["id"]: i["check"]["ids"] for i in d["inputs"] if i["role"] == "disc"}, {g: [v[2]] for g, v in GAMES.items()})
        for g in d["games"]:
            self.assertEqual(g["name"], GAMES[g["id"]][0] + SHOWN[self.states[g["id"]]])


if __name__ == "__main__":
    if SH is None:
        print("player_kit_test: no POSIX sh here: skipped")
        sys.exit(0)
    unittest.main()
