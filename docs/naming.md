# Naming

**Qilin** is the author's name. It goes on the tools that do the recompiling, not on the games. **Flipper** is the GameCube's graphics and I/O chip, and AV is Amusement Vision, the studio behind all four games.

| Thing | Name | Notes |
|---|---|---|
| The project | AV-Flipper--QilinRecomp | the four games and the toolchain that ports them |
| The recompiler | `qilin`, `qilin-disc`, `qilin-dsp` | the author's tools, as in the sibling projects |
| The tools' and shared layers' namespace, macros and targets | `qilin::`, `QILIN_*`, `qilin_*` | `recomp/`, `disc/`, `runtime/`, `host/` |
| The games' shared runtime | folder `flipper/`, namespace `avf`, variables `AVF_*`, tests `flipper_*_test` | |
| The programs | `supermonkeyball`, `supermonkeyball2`, `fzerogx`, `fzeroax` | named after the game, since players start the game |
| A game's data folder and settings | `qilin/<program>`, `<program>.ini` | the four are kept apart |
| Disc options | `QILIN_SMB_DISC`, `QILIN_SMB2_DISC`, `QILIN_GX_DISC`, `QILIN_AX_DISC` | short names `smb`, `smb2`, `gx`, `ax` in `avf.sh` |
| A game's build data | `data/<disc ID>/plan.tsv`; `builds_`, `not_linked_` and `modules_<disc id>.inc` in `recomp/src` | by disc ID, as a game can have several builds |
| Downloads | `AV-Flipper--QilinRecomp-<version>-<system>` | one per system, holding the four games |
| Lifted functions | `fn_<address>` | the address in the original `main.dol`, or the module's lifted placement |
| Places in a build | the SDK's own function names; `game_*` for the game's code | `recomp/src/builds.hpp` |
| The older hardware probe | targets `av-flipper-*`, option `AVF_PROBE` | [probe.md](probe.md) |

`GEZE8P` in `data/` and `recomp/src/builds.cpp` is Billy Hatcher and the Giant Egg. It is not a game of this project: its fully known SDK is where the shapes used to find functions in the four games come from, and the tests that need no disc use it.
