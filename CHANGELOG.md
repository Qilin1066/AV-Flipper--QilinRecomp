# Changelog

## [Unreleased]

Nothing has been released. The two Super Monkey Ball games run in tests; nothing is ready to play yet.

### Changed

- The project now stands on the runtime of the Qilin GameCube recompilations, taken from Billy Hatcher QilinRecomp 0.5.4: one runtime for Super Monkey Ball, Super Monkey Ball 2, F-Zero GX and F-Zero AX, and one program for each.
- The earlier register-level boot probe is kept as a side tool behind `-DAVF_PROBE=ON` (`docs/probe.md`).
- `main.dol` is recognised by its SHA-256, and disc images and extracted folders are read without DolphinTool.

### Added

- F-Zero GX's main module, which is on the disc in a scrambled file, is made by running the game's own loader out of your disc (`recomp/src/module_loader.cpp`).
- Each game's description: its SDK functions, its REL modules and its plan (`recomp/src/builds*`, `data/`).
- CI on Linux (x86-64 and ARM64), macOS and Windows, with address, undefined-behaviour and thread sanitizers.
- A check that fails CI when a disc image, DOL, REL, lifted code or unlisted binary is in any commit (`.github/scripts/check_no_game_data.py`).
