# AV-Flipper--QilinRecomp: Super Monkey Ball 1 and 2, F-Zero GX and F-Zero AX

A static recompilation of four games by Amusement Vision, in one project:

- **Super Monkey Ball** (SEGA, GameCube, 2001), disc `GMBE8P`
- **Super Monkey Ball 2** (SEGA, GameCube, 2002), disc `GM2E8P`
- **F-Zero GX** (Nintendo and SEGA, GameCube, 2003), disc `GFZE01`
- **F-Zero AX** (Nintendo and SEGA, Triforce arcade board, 2003), disc `GFZJ8P`

Each game's own PowerPC code is translated ahead of time into C++23 and compiled with a native runtime and a Vulkan 1.3 renderer. There is no interpreter, JIT or emulator underneath. The four share one runtime (`flipper/`) and come out as four programs: `supermonkeyball`, `supermonkeyball2`, `fzerogx` and `fzeroax`. The project aims at 64-bit Windows, Linux and macOS on x86-64 or ARM64, the iPad and iPhone through the Mac download, and Android.

> **All four games are in development.** The downloads on the [releases page](https://github.com/Qilin1066/AV-Flipper--QilinRecomp/releases) are early test versions. All four games run and play in scripted tests on Windows. See [Status](#status) for how far each game gets, and [the player's guide](docs/playing.md) for keys, controllers, saves and settings.

> **No game data is included, and none ever will be.** You need your own copy of each game. Its code is generated from your disc on your own computer and stays in your build folder.

## Your disc

| Game | Release | Disc ID | Revision | `main.dol` SHA-256 |
|---|---|---|---|---|
| Super Monkey Ball | USA | `GMBE8P` | 0 | `0689361ba7c7abbd3e62e387182052a25975e29d10aaf5bf85dd1bfc2123e324` |
| Super Monkey Ball 2 | USA | `GM2E8P` | 0 | `06f5875c39ebfb5548ce4c069a9abb76ae41aa010650d654d990d16f495fa91f` |
| F-Zero GX | USA | `GFZE01` | 0 | `46cae7e7ef551ccd628d2bb2fddb30fa9216b2dbb98a0fcf6e48618d8a92c9a8` |
| F-Zero AX | Japan, sold as "Rev E" | `GFZJ8P` | 0 in the disc's header | `76ef377c246685a80f537ab395aa7092d30db95dedbe351791f98471a1bfbd6a` |

- These four builds are the ones the project knows, by the SHA-256 of `main.dol`.
- **Other regions and revisions are not officially supported.** The build of a European or Japanese disc, or of a later revision, describes it by its likeness to the known one, and stops with a list if it doesn't find all it needs. What it can do without is named, and the game stops if it calls that; if it is a part of the memory card's code, the game can't save. If it goes through, the game may still show errors. The finished build and the program's log say so, and `region.txt` beside the build has a line that starts with `report`: it holds no game code, and you can send it to the project.
- **Tried that way:** Super Monkey Ball (Europe), `GMBP8P` revision 0 (`main.dol` SHA-256 `de983428e9925cd65c7e1ef02d459a71db5bfcdb2f76a69f3ba4d75918a92095`), builds and plays here on a Mac: the menus and the first floor, at 50 Hz. Saving wasn't tried, and the wider picture, pictures between frames and motion control stay off, as for every release found by likeness.
- The F-Zero AX disc's header doesn't hold the arcade revision letter. "Rev E" is how the dump used here was labelled.
- **File types:** a disc image (`.iso`, `.gcm`, `.ciso`, `.gcz`, `.rvz`, `.wia` or `.tgc`; trimmed, scrubbed and NKit images too), one in an archive (`.zip`, `.7z`, `.gz`, `.xz`, `.zst`, `.bz2`) or in parts (`.001`, `.part1`, `.z01`), or the folder one was extracted into (the one with `sys` and `files`). RAR and CHD files have to be unpacked or turned back into an ISO first. A file is told by its contents, whatever its name: [the list](docs/playing.md#kinds-of-disc-file). The project reads them itself: GameCube discs aren't encrypted, and nothing else has to be installed.
- **From your own console:** see [Dolphin's guide to ripping games](https://dolphin-emu.org/docs/guides/ripping-games/).
- **Checking a disc:** `qilin identify <image or folder> --json` says what it is and whether it is one of the four.

## Status

All four games run and play with the new runtime on Windows, in scripted runs without a window. Their sound has been measured against the discs. F-Zero AX takes coins and sells and reads licence cards ([how to put one in](docs/triforce.md#playing)).

| Game | Its code lifts to C++ | State |
|---|---|---|
| Super Monkey Ball | yes, with its 11 modules | in development: Beginner, Advanced and Expert run through to the credits; the party games run |
| Super Monkey Ball 2 | yes, with its 20 modules | in development: the story runs through its ten worlds to the credits; all twelve party games run |
| F-Zero GX | yes, with its 15 modules | in development: time attack races driven to the finish, results and ghosts; Grand Prix (driven by the game's own AI), VS for two, story chapter 1 and the garage run; VS for three and four to the results; cups to their interview and staff roll; the whole story to its ending |
| F-Zero AX | yes, with its 15 modules | in development: attract mode, coins, licence card, a race on each of the six courses to its finish and results (driven by the game's own AI), and time attack to its ranking |

| Part | State |
|---|---|
| Recompiler: decoder, function discovery, lifter, modules, DSP microcode | written; tested against a reference; lifts all four discs whole |
| Runtime: OS, disc, video, controllers, memory cards, sound, GX and the Vulkan renderer | from the author's GameCube recompilations, being adapted to each game's SDK |
| F-Zero AX's arcade hardware | written from reading the game's code; the game runs on it; linked cabinets aren't there |
| Downloads for Windows, Linux, macOS, iPad and Android | all build on GitHub. Windows: Super Monkey Ball and F-Zero GX were built from their discs with the download and run, without a window. Android: Super Monkey Ball builds for a phone with the app's own steps, run on a PC, and the app passes its self-test in an emulator; no game has been started on Android. Linux: no game has been built from the download. macOS: built and its parts checked on GitHub's Macs; no game has been built from it on a Mac or an iPad |

While a game runs, its settings menu lists the saves on both memory cards and exports or imports them, and saves a picture of the game or a bug report (F12 and F9 while you play). It speaks English, German, French, Spanish and Italian, in your system's language unless you choose another on its Game page; these are machine translations, so corrections are welcome. If the graphics driver stops, the game starts drawing again and goes on. If a game says the disc can't be read, `qilin-disc verify` tells whether your image is damaged.

An earlier prototype ran each game's start-up code and stopped long before a title screen ([docs/probe.md](docs/probe.md)).

Something doesn't work? [Troubleshooting](docs/troubleshooting.md) goes through the launcher's messages and what helps.

The packaging for every system is in `tools/player-kit/`. A version tag builds, checks and publishes the downloads ([docs/design.md](docs/design.md), "Releases").

## Building

You need CMake 3.25 or newer, Git, a C++23 compiler (Visual Studio 2022 17.10, GCC 14, Clang 19 or Xcode 16, or newer) and, to run anything that draws, a Vulkan 1.3 driver. CMake fetches the libraries at pinned versions ([docs/provenance.md](docs/provenance.md)).

Without a disc, this builds the recompiler, the runtime and every test:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

With your own disc, name it with the game's option and build that game:

| Game | Program | Option | Short name |
|---|---|---|---|
| Super Monkey Ball | `supermonkeyball` | `QILIN_SMB_DISC` | `smb` |
| Super Monkey Ball 2 | `supermonkeyball2` | `QILIN_SMB2_DISC` | `smb2` |
| F-Zero GX | `fzerogx` | `QILIN_GX_DISC` | `gx` |
| F-Zero AX | `fzeroax` | `QILIN_AX_DISC` | `ax` |

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DQILIN_SMB_DISC=/path/to/your/disc.rvz
cmake --build build --config Release --parallel --target supermonkeyball
build/supermonkeyball /path/to/your/disc.rvz
```

Visual Studio puts the programs in `build/Release`. The options can be given together. The build copies `main.dol` out of the disc, lifts it and the disc's REL modules to C++ in `build/games/<program>`, and compiles that; each compile can take about 1.5 GB of memory, so use a lower `--parallel` on a small machine. The program reads the rest of the game from the same disc as it runs.

On Linux and macOS `./avf.sh smb --disc <your disc>` does all of this and starts the game (`./avf.sh --help`). On Windows, use the `Play <game>.bat` files.

## The tools

None of their output belongs in the repository.

```sh
build/qilin-disc info|list|extract|dol <disc>              # the disc
build/qilin-disc verify <disc>                             # reads all of it: is the image damaged?
build/qilin identify <disc> --json                         # which build is it?
build/qilin info|insns|cfg|coverage|suspects main.dol      # sections, listing, functions, coverage
build/qilin modules <disc>                                 # its REL modules
build/qilin lift main.dol -o out --plans data --rel-disc <disc>
build/qilin-dsp lift main.dol -o dsp_ucode.cpp             # the DSP microcode as C++
```

## Layout

| Path | What |
|---|---|
| `recomp/` | The recompiler: DOL and REL loaders, decoder, function discovery, lifter, the builds' descriptions, and the DSP microcode's lifter |
| `disc/` | The disc reader and `qilin-disc` |
| `runtime/` | The guest CPU state, address space and error reports for lifted code |
| `host/` | The platform layer: window, Vulkan presentation, controllers, sound output, paths, and the DSP core |
| `flipper/` | The games' shared runtime: OS, disc, video, controllers, memory cards, sound, the GX renderer, settings. `flipper/games/` tells the four apart |
| `data/<disc ID>/` | `plan.tsv`: which code is lifted, replaced natively or dropped |
| `tools/player-kit/` | The downloads and their launcher, for every system |
| `src/`, `tests/`, `tools/local_recomp/` | The earlier hardware probe, a side tool ([docs/probe.md](docs/probe.md)) |
| `docs/` | [The player's guide](docs/playing.md), [troubleshooting](docs/troubleshooting.md), [design](docs/design.md), [sources and licences](docs/provenance.md), [names](docs/naming.md), [the Triforce board](docs/triforce.md) |

[AI_HANDOFF.md](AI_HANDOFF.md) says where the work stands and what comes next.

## Licence

All rights reserved. No licence is granted for this project's own code or documentation: nobody may use, copy, change or distribute it without the owner's explicit written permission ([LICENSE](LICENSE)). Third-party parts keep their own licences: [docs/provenance.md](docs/provenance.md).

This project is not affiliated with or endorsed by SEGA or Nintendo. The games' names are used only to say what it works with.
