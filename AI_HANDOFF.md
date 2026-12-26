# Development handoff

State on 23 December 2026, branch `main`. Read this, then [docs/design.md](docs/design.md) and [docs/shared-lessons.md](docs/shared-lessons.md) (how faults are found and improvements judged in all 18 sister ports). `README.md` is for players; this page is for whoever continues the work.

## Where things stand

The project moved from a register-level boot probe to the runtime of the author's GameCube recompilations, seeded from Billy Hatcher QilinRecomp 0.5.4. One runtime (`flipper/`) serves four programs.

**All four games play with the new runtime** (Windows, scripted off-screen runs, no sound device). F-Zero GX's time attack and one F-Zero AX race were driven to their finish and results by controls alone. Sound was compared with the disc's as captured files, except Super Monkey Ball 2's. Nobody has played or listened by hand. Unless it says otherwise, everything below was checked by reading code, by lifting, and by tests that need no game.

| Program | Disc | SDK functions placed | Lifts | Blocked by |
|---|---|---|---|---|
| `supermonkeyball` | `GMBE8P` | yes | `main.dol` and 11 modules | plays: Beginner, Advanced and Expert whole, with Extra and Master floors, the ending and the credits (the test driver moved the ball); all party games tried; saves and replays load again |
| `supermonkeyball2` | `GM2E8P` | yes | `main.dol` and 20 modules | plays: the ten story worlds with their films, the ending and the credits, Challenge Beginner (the test driver moved the ball); all party games tried, few to their results; saves and replays load again |
| `fzerogx` | `GFZE01` | yes | `main.dol` and 15 modules | plays: movies, five time attacks to the results, ghost and replay, a Grand Prix's races (driven by the game's own AI through a debug switch), VS for two, story chapter 1, the garage, saving; the start of the 15 open-cup courses. VS for three and four to the results and total ranking. All nine story chapters start, and 2 to 9 were each lost and won, with their films, saves and the ending after the last (won with help from the test driver: energy refilled, rivals slowed, cars moved; chapter 3 on Hard, chapter 6 only past its bomb). A Ruby Cup was played whole, and a Diamond Cup won in the Master class to its ending and staff roll (classes and cups opened in memory). Not tried: the Sapphire and AX cups, and what follows a Master cup's tickets. Fire Field's flat white facets are taken to be the game's own |
| `fzeroax` | `GFZJ8P` | yes | `main.dol` and 15 modules | runs: attract mode, coins, licence card, races, time attacks to their finish, ranking and name entry (Port Town and, without a ranking place, Mute City), a race on each of the six courses to its finish and results (driven by the game's own AI through a debug switch), the licence card written and read back over several races, rankings, every page of the test menu opened and left again. Linked cabinets not tried |

**F-Zero GX's module 1** is in the scrambled file `enemy_line/line__.bin`. The project's owner decided that the build may unscramble it from the player's own disc by running the game's own code, and only that file. Keep it so: no key, no version of the algorithm in this project's code or words, and no unscrambled bytes in a file, a log or the repository. How it works: [docs/design.md](docs/design.md), "Modules".

Done and checked without a game (details in `docs/design.md`):

- Discs: images, `.zip` files holding one, and extracted folders are read and identified. A wrong disc is refused by name.
- Every native in `flipper/src` is accounted for in every game's description (`python recomp/tests/places_test.py`).
- Lifting with the plans leaves no function as a stub in any of the four games, modules included. A dropped function that is reached stops the program and is named.
- F-Zero AX's cabinet board, wheel motor, card reader and fixed controls ([docs/triforce.md](docs/triforce.md)).
- Wider pictures, pictures between frames and draw distance work in both Super Monkey Ball games (`flipper/games/monkeyball_cameras.hpp`, with each game's own part in `supermonkeyball.cpp` and `supermonkeyball2.cpp`). Both F-Zero games have them too (`flipper/games/fzero_cameras.hpp`, with each game's return addresses in `fzerogx.cpp` and `fzeroax.cpp`): 16:9 is the games' own wide picture, and wider ones start from it.

F-Zero GX's runs log reads of the command processor's counters (CC000040 to CC00004E), which the runtime answers with 0 as "not modelled". What the game does with them hasn't been looked into.

The Windows download was tried on 23 December 2026 as a player gets it (the launcher and the compiler it holds, nothing fetched): Super Monkey Ball and F-Zero GX build from their discs in 4 to 6 minutes with two compilers, and run off-screen. For Android, `DeviceBuild.java` run on a desktop JVM with the APK's compiler kit makes Super Monkey Ball's ARM64 library; it has not been loaded on a device.

Since then (e5c1eeb, 4e73a9f, and the Android work after them):

- **A lost device** (`draw_again` in `main.cpp`): the window, the device and the renderer are made again and the game goes on. `AVF_TEST_DEVICE_LOST=<seconds of game time>` takes a frame's answer for a lost device. Until a card can be drawn with again the window waits and can be closed (`Display::wait_for_card`); `QILIN_TEST_NO_CARD=<n>` answers the first `n` looks for one with no. Only that has been tried, on Windows; no driver has really stopped.
- **Memory cards in the menu** (`cards_section` in `menu.cpp`, the card's side in `card.cpp`): tested on Windows. On Android, Export and Import go through the system's file picker (`Picker` in `menu.cpp`, `GameActivity.startActivityForResult`): it compiles; nobody has run it.
- **Pictures from the menu** (`pictures_section` in `menu.cpp`): screenshots and F9's captures are encoded and written on one background thread (`shot_writer_`). On Android they are written to the app's own `sharing` folder and copied to where the file picker says (`share_next_picture`, `take_picked_file`): nobody has run that on a phone.
- **The phone's kept objects** (`ObjectCache.java`, used by `DeviceBuild.compileAndLink`): the class is tested on a desktop JVM; no phone has built with it.
- **The lifted files' split** (`file_ends` in `recomp/src/main.cpp`): `--files` shares out the instructions, not the functions, so no one file holds a build up.
- **Android's surface** (`recreate_surface` in `host/src/display.cpp`) is made again each time the app comes to the front, and waited for while the system has it. Written from SDL's code; untested on a device.
- **Effects built ahead** for GPUs without dynamic blend state (`flipper/games/blend_states.hpp`, made by `tools/blend_states.py` from the `pipelines.keys` files of runs), and background threads kept off a phone's fastest cores (`flipper/src/priority.cpp`): not measured on such a GPU or a phone.
- **A damaged disc image** ends as the console's drive error with a message on screen (`fail_drive` in `dvd.cpp`); `qilin-disc verify` checks an image.

Not done: play by hand in any game, listening, a game started on Android, the other downloads, any system but Windows. `flipper_render_test` and `qilin_launcher_build_test` each failed once in a full CTest run on 22 December and passed when run again. Nobody has found out why.

## Rules

- Nothing from a game goes into the repository: no disc files, disassembly, lifted code, screenshots or keys. Addresses, sizes, hashes and your own words are fine. Run the check below before committing.
- An unknown stops the program with a message naming it. Never fake an answer to get further.
- Every address belongs in a build's description (`recomp/src/builds_<id>.inc`), found in that game's own code. A shape match is a candidate, not a fact.
- Record where facts came from in [docs/provenance.md](docs/provenance.md). Don't copy GPL code. `smb-decomp` has no licence: names and addresses only.
- Runtime code: no `std::format`. CI builds with GCC 14, Clang 19, Apple Clang and MSVC, with warnings as errors on all but GCC.
- A text the player sees is written in English in the code and gets its line in `flipper/src/menu_phrases.inc` (the settings menu, notices, message boxes; `menu_text.hpp` says how) or in the Android app's `res/values*/strings.xml`: whole sentences, values as numbered places. `flipper_menu_text_test` and `tools/tests/android_words_test.py` name what is missing. Log lines, file names and settings keys stay English.
- Comments and documents say what is true now.

## Commands

Everything without a disc (Windows; elsewhere the same without `--config Release` and `-C Release`):

```powershell
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel 4
ctest --test-dir build -C Release --output-on-failure
```

One game, from your own disc (`QILIN_SMB_DISC`, `QILIN_SMB2_DISC`, `QILIN_GX_DISC`, `QILIN_AX_DISC`):

```powershell
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release "-DQILIN_SMB_DISC=C:/discs/smb.rvz"
cmake --build build --config Release --parallel 4 --target supermonkeyball
build/Release/supermonkeyball --headless C:/discs/smb.rvz
```

`--headless` has no window, GPU or sound; `--offscreen` draws without showing. Prefer them for test runs. `AVF_*` variables (dumps, input scripts, logs) are described where they are read in `flipper/src`.

The recompiler alone:

```powershell
build/Release/qilin identify C:/discs/smb.rvz --json
build/Release/qilin-disc dol C:/discs/smb.rvz main.dol
build/Release/qilin_build_test main.dol                       # the description against the code
build/Release/qilin lift main.dol -o out --files 48 --plans data --rel-disc C:/discs/smb.rvz
build/Release/qilin sdk main.dol                               # SDK functions by shape (candidates)
```

Before a commit, and what CI's first job runs:

```sh
python3 .github/scripts/check_no_game_data.py --worktree      # the files on disk
python3 .github/scripts/check_no_game_data.py                  # every commit
python3 .github/scripts/test_check_no_game_data.py
```

The older probe ([docs/probe.md](docs/probe.md)): `-DAVF_PROBE=ON`, target `avf_probe`, `ctest -L avf_probe`.

## Map

| Look at | For |
|---|---|
| `recomp/src/builds*`, `not_linked_*.inc`, `modules_*.inc` | what is known about each game's build |
| `data/<ID>/plan.tsv` | what is lifted, replaced, wrapped or dropped |
| `flipper/src/{os,threads,dvd,vi,pad,exi,ar,card}.cpp` | the native SDK libraries |
| `flipper/src/{gpu,recorder,renderer,texture}.cpp` | the graphics path |
| `flipper/src/dsp.cpp`, `disc_stream.hpp`, `host/src/dsp_*` | sound |
| `flipper/src/rel_module.cpp`, `recomp/src/rel.*` | modules |
| `flipper/src/triforce/`, [docs/triforce.md](docs/triforce.md) | F-Zero AX's arcade hardware |
| `flipper/games/` | what is each game's own |
| `tools/player-kit/games.sh` | the games' names and states in the downloads |
| `.github/workflows/` | CI, and the downloads: a tag `v<X.Y.Z>` publishes them ([docs/design.md](docs/design.md), "Releases") |

## What to do next

1. Play both F-Zeros by hand; then F-Zero GX's Sapphire and AX cups (`--offscreen`, `AVF_DUMP`, `AVF_INPUT`).
2. Play the Super Monkey Ball games by hand. A run that saves pictures is slow: don't judge speed by it.
3. Watch for the renderer's one-time log lines (zfreeze, palettes over frame-buffer copies, copies used at another size): each names a feature a game needs that isn't written.
4. Listen to the sound. Nobody has yet.
5. When a game plays, change its state in `tools/player-kit/games.sh`, `recomplauncher.json`, `README.md` and here.
6. Before any release: read the open points in [docs/provenance.md](docs/provenance.md) (the owner decided on 24 December 2026: no licence, all rights reserved), try the downloads on each system, and give the repository the four secrets of the Android release key ([docs/design.md](docs/design.md), "Releases"): without them a release has no APK. The release jobs have never run.

Left for later, with what each takes:

- Recording a frame's vertices as fast as the sister projects do (Billy Hatcher's `PodBuffer` and `CommandScan` in `recorder.cpp` and `gpu.cpp`): large, on the hottest path. It needs captured command streams of all four games drawn before and after, byte for byte the same.
- iPad: touch controls (there are none; a controller is needed). They could be laid out as Android's `TouchLayout`; it takes a device to try them on.
- Vsync changed without a new swapchain (`VK_EXT_swapchain_maintenance1`'s present modes): saves a short hitch in the menu only.
- The last good settings file kept beside the settings, for one a crash left empty: writes are already atomic, so it is rare.
- A crash report that lists the host's callers after the failing address, and, outside Windows, a word at the next start that the last run crashed.
- At most 30 pictures between frames while a phone is hot; brightness, contrast, gamma and an aid for colour blindness in the last pass; night mode and balance for the sound (mono is the console's own setting, on the Game page).
- `recomplauncher.json` could name the known dumps by size and CRC-32: only their `main.dol`s' SHA-256 are known here.
- Fewer headers in the lifted files: measure one file's compile first.
- `docs/provenance.md`: whether names and addresses from a project without a licence file (the Super Monkey Ball decompilation) may stay as facts is the owner's to say.

## Not verified

- The changes taken over from the sister projects on 25 December 2026: checked by compiling each changed file and by the save, settings, menu text, kit and Android logic tests. No game was run with them, no controller, second graphics card, zoomed boost in the F-Zeros or phone was tried, and the release workflows have never run.

- The German, French, Spanish and Italian of the menu and the Android app are machine translations that no native speaker has read.
- GCC, macOS, Linux and Android builds of the new tree: CI has not run on it yet.
- F-Zero AX: the lamps' numbering, the card reader's printing, linked cabinets, and the arcade revision letter of the disc.
- F-Zero AX stopped by itself in two of about thirty speeded-up test runs on a busy PC, and neither stop came again: once "the decoder has lost its place" in a display list, in a race at 12 times normal speed; once a C++ exception on the main thread at 8 times, which the crash report didn't name then and does now. The causes aren't known. Since then: the game's clock stands still for a late GPU counted from the moment a frame is handed to it, and for as long as it takes (`hold_for_gpu`, `flipper_fifo_test`), a way to the first kind of stop that was found by reading and isn't shown to be that run's; its message says what was last loaded into the list's memory, and `AVF_BAD_COMMAND_MEM=<file>` keeps the memory. Memory the system refuses is asked for again for two seconds (`qilin_crash_report_test_memory`), and the threads started while a game runs can be done without. Twelve more speeded-up runs, six of them past the place in the race, showed neither.
- F-Zero GX stopped the same way in its story (chapters 3 and 7, 3 of 6 runs at twice the speed), and there the cause is known: it gives the GPU a frame, then loads another pilot's face from audio RAM over one that frame still draws. A load from audio RAM or the disc now ends only once the GPU has read what it was given before (`gpu_has_read`, `ar.cpp`, `dvd.cpp`; `ar_test`, `dvd_test`, `render_test --fifo`); seven runs since, no stop. F-Zero AX's stop in a display list was the same: with its loads landing at once it came again at the same place, its face loader (8004BC74) having written over the unread list; as it is now the run goes on past it. A load the game doesn't wait for, only counting frames, lands before the next frame is given (`land_before_frame`): tested alone, not met in a game. Memory the game's own code writes while a frame is unread isn't covered.
- Super Monkey Ball 2's replay of a goal stopped three times where the test driver had thrown the ball 128 units in a frame: its sparks fill the 64 KB pool of a frame, and the game writes through the allocation unchecked (80353674). An ordinary ball is very unlikely to (by reading). In its title's rankings a stray letter shows at the far left of a wide picture.
- MusyX's count of lost DSP time answers none in both Super Monkey Balls (`game_SoundTimeSpent`): a late frame ended the music for good. Shown with frames made late on purpose; not run at normal speed.
- A wait of a quarter of a second or more is named in the log ("held up:", `held.hpp`).
- Flush-to-zero (FPSCR's NI) in Super Monkey Ball: its 2001 system library never sets it (the other three games' `OSInit` does), so a console may have kept results below 1.2e-38 that lifted code makes zero. Measured with a counting build over the attract mode, menus and two beginner floors: such results come up only in the goal's tape, a motion blur's strength, the stage parts' speeds worked out as a stage loads, and a few matrix products. The tape, nearly all of them, was worked out both ways from the same state, over 70,000 calls: no stored value differed by more than 2e-38. So it isn't known to change anything a player sees. The mini-games and later floors weren't measured.
- The streamed music of both F-Zeros: after a gap in it (a busy PC), the games' own library could fill the half of its ring that was playing, so that every 46 ms began with sound from 93 ms before until the music ended. `music_ring.cpp` leaves out the looks that led there. Seen and measured in F-Zero GX; F-Zero AX has the same code and builds with it, but hasn't been run with it.
