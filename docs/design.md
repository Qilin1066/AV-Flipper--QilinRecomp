# Design

## Targets

Super Monkey Ball, Super Monkey Ball 2, F-Zero GX and F-Zero AX: their PowerPC code translated ahead of time into C++23, the console libraries that touch hardware replaced by native code, and one Vulkan 1.3 renderer for every system: 64-bit Windows, Linux and macOS (through MoltenVK) on x86-64 and ARM64, with the iPad and Android kits, and the Raspberry Pi 4 as the low-end reference. No interpreter or JIT for the games' code. Efficiency first, then accuracy. **An unknown stops the program with a message naming what was reached; it is never papered over.**

## Where this design comes from

The four games were made by one studio and link the Dolphin SDKs of 2001 to 2003, as the author's other GameCube recompilations do. So the project uses the family's runtime: Mario Kart: Double Dash!! QilinRecomp's, as adapted by Billy Hatcher QilinRecomp (0.5.4), which this repository was seeded from. This page is a reworking of that project's design page. What each part took from where is in [provenance.md](provenance.md).

The project's first approach, running start-up code against register models, is now a side tool ([probe.md](probe.md)).

## One runtime, four programs

`flipper/` is compiled once. A game adds three things:

- **Its description**, in `recomp/src/builds.cpp` with `builds_<id>.inc`, `not_linked_<id>.inc` and `modules_<id>.inc`: every address the lifter and the runtime use, what the SDK of that game lacks, and its REL modules.
- **Its plan**, `data/<ID>/plan.tsv`: what happens to each range of its code.
- **Its `Game`**, `flipper/games/<program>.cpp`: names, and natives over the game's own code. `select.cpp`, compiled once per program, picks it.

The lifted code comes from the player's disc. CMake's `avf_game()` does that for each game whose disc option is set; without discs, everything else is built and tested.

| Program | Disc | Console | Files the lifted code is split into |
|---|---|---|---|
| `supermonkeyball` | `GMBE8P` | GameCube, NTSC | 48 |
| `supermonkeyball2` | `GM2E8P` | GameCube, NTSC | 48 |
| `fzerogx` | `GFZE01` | GameCube, NTSC | 48 |
| `fzeroax` | `GFZJ8P` | Triforce arcade board, Japanese | 64 |

## Builds and regions

Every value that belongs to one build lives in its description, as a named **place**: a function, by its SDK name, or a datum. A datum has a **witness**, a function whose code refers to it. The runtime asks for `build::at("OSInit")` and never holds an address of its own. Places in a game's own code are named `game_*` and may be missing, in which case that enhancement is off.

A known build is chosen by its `main.dol`'s SHA-256, never by the disc ID alone. Another region or revision is described by likeness (below). The known disc's own ID and revision with another `main.dol` is refused as changed or damaged, except for F-Zero AX, whose header doesn't say its revision. A program plays only the disc it was lifted from. Each game keeps its saves, settings and log in its own folder. F-Zero AX looks for F-Zero GX's saves on a card in slot B, so its description takes GX's card codes as well.

What a region changes in the runtime is set by the build's description (`video`, `japanese`, `languages`), not by a setting. A European build starts with PAL's 50 fields a second and may ask for EuRGB60 (59.94). Pacing, the display's refresh, the pictures between frames and the menu's texts follow the mode shown (`flipper/src/tv.hpp`). MPAL, the development boards' modes, PAL with progressive scan and the 3D scan mode stop with a message that names them. A save's comment is read as Shift JIS or Windows-1252 by its game code's last letter. The return addresses in `flipper/games` belong to the four known builds: in any other they are translated where all of the cameras' code was found to be the same, and otherwise the wider picture that depends on them and motion control are off. The numbers of modes and scenes are taken to be the same only where every function the shapes know them by is the same code; that is likely, not proven.

Only the arithmetic and the settings of this were tested (`flipper_region_test`). No European or Japanese home release has been run.

A library routine the runtime replaces must be accounted for in every game: it has a place, or it is in the `not_linked` list because that game's program doesn't contain it. One in neither list stops the program at start-up with the full list of such names. CTest's `avf_places_test` checks this for the four tables without a disc.

Before a build is lifted or run, `verify_build` checks the description against the code: the start-up code sets `r1`, `r2` and `r13` to the values given, `__start` calls what it should, every function place is the start of a function, and every datum is referred to by its witness. `qilin_build_test <main.dol>` runs the same checks.

**Other regions and revisions.** The project has only the four known discs. A disc of the same game with another `main.dol` is described when it is built (`region_match.*`, `region_disc.hpp`):

- `shapes_<id>.inc` holds, for each known build, hashes of the functions around its places: one with only the links masked ("the same code") and one with every constant masked. It also holds the addresses each function calls and refers to, the references that give each datum, and the return addresses the hooks use. `qilin shapes <disc image>` makes it. There is no game code in it.
- A match starts from code that occurs exactly once on both sides. Its calls, its data and its neighbours then settle the next ones. Two candidates, or two witnesses that disagree, give no match. The game's own places need the same code; so do return addresses.
- A system routine whose own code changed is then looked for by where it stands, as a library is linked in one order: `OSInit` is what `__start` calls after `DBInit`; a routine is the one function between two neighbours already found that stand around it in a known build; and several in a row, as many as the known build has there, are taken in turn if each calls what it did. A routine is said to be left out by the linker only when every function in its place is another one and nothing calls it. `region_test` tries each rule on a made-up program, moved, changed and with a routine taken out.
- Two library routines can have the same code but for the data they use, and one build may have only the one and another only the other. Where the known tables show that, the data must agree as well. A function whose code is another routine's in another known game is never taken for this one.
- A datum found by one witness must lie in the known order among what is close to it. One that lies beside what its witness forms counts only if what is on its other side moved as far.
- A library place that isn't found this way is looked for by the other three games' shapes, whose SDKs are of other dates. `__start` is main.dol's entry, and `main` is what it calls between `__init_user` and `exit`. A replaced routine whose own code changed is found where at least two functions that are the same code call it and one of its neighbours is where it was. The report names each place found so.
- Modules are paired by their file's name without its first part (`fze.movie.rel`, `fz.movie.rel`).
- `verify_build` checks the result as it does a known table. An SDK place that is needed and not found stops the build with the list. A missing `game_*` place turns its enhancement off, and the report names it.
- `region_needs.hpp` lists the library places a build can do without, each with its reason; every other one is needed. The build goes on without those and names them as it is built, at each start and in `region.txt` (`unfound`). Every function that could be the missing one is made to stop the program by its name if it is called: those that code found to be the same calls in its place, and the unknown ones beside its nearest known neighbours. If there is no such function either, a call couldn't be told, and the build stops as for a needed one. A few routines run as the game's own code instead, as they only compute or give the cache a hint.
- The card's missing routines (`before_save`) stop the program before the game changes a card at all, so that no save is left half made. Such a build can't save.
- The plan is moved function by function. What wasn't matched is lifted, unless it lies in a replaced library and uses that library's own data: then it stops the program by name if it is called. A routine the known program has and this one lacks goes to its `not_linked` list only if its neighbours are found side by side.
- PAL's `OSGet/SetEuRgb60Mode` is found as NTSC's `OSGet/SetProgressiveMode` with the other flag.
- The description is kept in `region.txt` beside the build and inside the program. `Build::like` names the known build it was made from and `Build::sites` holds the return addresses. Saves use the disc's own game code, so regions don't mix; another F-Zero AX keeps its cabinet's memories in a folder of its own.

What `qilin_region_test` shows with the four known discs, their tables hidden: from its own shapes each is found whole. From another game's, with its own shapes left out, no place is wrong and between 85 and 194 are found. With `main.dol` taken apart (functions reordered, new ones between, data moved) every place is found. With other constants in some functions as well, 1 to 5 places in the changed functions are missing and none is wrong. Without each library place in turn, the build goes on for 56 to 104 of a game's and refuses for 127 to 174. With each library routine's code changed in turn, 34 to 70 of a game's are found by what is around them and none is wrong. That is a made-up region, not a real one.

**How the places were found.** Billy Hatcher (`GEZE8P`), whose SDK is fully mapped, is kept as the shape source. `sdk_fingerprints.inc` holds each of its SDK functions' shape: the instructions with everything a link changes masked out, hashed. `qilin sdk <main.dol>` lists where those shapes occur in another game. That gives candidates only; each game's table was then made by reading its code and, where one exists, a public map ([provenance.md](provenance.md)).

## The plan

- **lift**: translated to C++. Everything not listed: the game, and the libraries that only compute.
- **replace**: done natively in `flipper/src`: OS, DVD, VI, PAD, SI, EXI, ARAM and CARD. A lifted call reaches the native registered at that address. A replaced function with no native stops the program by name.
- **wrap**: lifted, with native code around it: OSLink and OSUnlink.
- **drop**: never reached on a retail machine: debugger stubs, MetroTRK, exception vectors.

GX stays lifted. Its writes to the write-gather pipe reach `gpu.cpp`, which decodes the command stream as the hardware would and hands it to the recorder (`recorder.cpp`) (stores the lifter knows to be the pipe's go into its buffer straight, a run of them at once: `recomp/src/lift.cpp`, pipe_runs). The renderer (`renderer.cpp`) draws the recorded frames on the main thread, and `texture.cpp` decodes the texture formats. The DSP microcode is read from `main.dol`, lifted to C++ by `qilin-dsp`, which knows it by its SHA-256, and run on `host/src/dsp_core.cpp`.

### Display lists kept decoded

Much of what a game draws is in display lists made as a model was loaded, the same ones each picture. A run (the primitives of one vertex format that follow each other in a list) is decoded once, at its second time, and its vertices and triangle indices stay in the GPU's buffers for all frames (`recorder.cpp`, `record_kept_run`; `kept_geometry.hpp`; `Draw::kept`). Each time one is drawn its commands are compared with a copy, and the vertex arrays' elements it names are known unwritten by the write watch the textures use, or compared where that watch has seen a write to their pages. One that changed is decoded as before and waits longer each time to be kept again.

All four compact vertex layouts are kept, a buffer each. What a vertex takes from the commands before the run must be known: a vertex without a normal has the last one sent, which `GroundVertex` leaves to the draw (`Draw::constants`), so such a run is kept once and drawn with any normal; in the two larger layouts that normal, and the matrix indices, are part of what the run is found by. Runs drawn one after another under one state are one draw where their indices lie one after another.

Decoded each time are runs of the full layout, runs of fewer than 12 vertices, everything in a DFF capture, and what other code reads by its primitives: flat runs (an orthographic projection, the game's 2D through the perspective, and a camera left at 4:3 in a wider picture: `hud::by_primitives`), and the sprites whose corners `interp.cpp` takes the middle of (`interp::sprite`).

`AVF_KEEP_LISTS=0` keeps none, to compare; `AVF_CHECK_DECODE=1` decodes each kept run again and stops at a difference.

## Modules (`recomp/src/rel.*`, `flipper/src/rel_module.cpp`)

All four games keep much of their code in REL modules on the disc, which they load wherever their heap has room and link themselves, several at a time.

The build reads every module from the disc, checks its SHA-256 against `modules_<id>.inc`, and lifts it at a placement of its own. Those placements start at `0x81900000`, outside the console's memory, so no address a game uses can be mistaken for a lifted one and no two modules overlap. Wherever lifted code forms an address in a module or its BSS, it adds the distance from there to where the game linked it (`qilin::rt::g_rel_delta`, two per module).

At run time OSLink is lifted and wrapped. As it returns, the module is recognised by its ID and then by its code, which must be word for word what linking the build's own file at that address gives. A module the build doesn't list, or whose code differs, stops the game.

**F-Zero GX's main module.** Thirteen of that game's modules import module 1, the main one, with the main loop in it. On the disc it isn't a REL but a scrambled file, `enemy_line/line__.bin`. Another module, `fze.sample.rel`, does nothing but open that file, make the REL of it in memory and link it. `modules_gfze01.inc` names it as module 1's loader, with the hash and size of the REL that comes out. The project has no unscrambling code or key of its own; the game's own code does the work, both times it is needed:

- **At build time** `qilin lift` and `qilin modules` run the loader's prolog, from your disc, on the tests' reference interpreter (`recomp/src/module_loader.cpp`), up to its call of OSLinkFixed. What it was about to link must be a REL with the expected SHA-256, or the lift stops. The REL is kept in memory and never written to a file; the C++ lifted from it goes into the build folder, like every other module's.
- **At run time** the same loader runs as lifted code. `rel_module.cpp` takes the REL from the game's memory as OSLinkFixed is called, checks the same hash, and then recognises the linked code like any other module's.

## Threads and time

Each guest thread runs on a host thread of its own and exactly one runs at a time; the scheduler (`threads.cpp`) hands the guest CPU over where the guest OS would switch. Interrupts (the retrace, the DSP, the disc, the pixel engine) arrive at safe points. The retrace is a timed interrupt from the host clock at the console's 59.94 Hz, or locked to the display's refresh where that is close enough. The game's time base runs from a monotonic guest clock that stands still while the game is parked (the settings menu). Turning interrupts back on (`OSRestoreInterrupts`, `OSEnableInterrupts`) is a safe point too, and sound code does it thousands of times a second: it takes one reading of the clock, and asks the timer sources only when a published deadline has come, something arrived from another thread, or a quarter of a millisecond has passed since it last asked (`deliver_restored`).

## What differs between the four SDKs

Each game links an SDK of another date. The structures the natives touch have the same offsets in all four. What differs is chosen per build (`SdkFacts` in `flipper/src/os.*`, and the places a build has):

| | Super Monkey Ball | Super Monkey Ball 2 | F-Zero GX | F-Zero AX |
|---|---|---|---|---|
| SDK | 2001 | 2002 | OS of March 2003 | OS of March 2003, CARD's debug build |
| `OSThread` | 0x310 bytes | 0x310 | 0x318 | 0x318 |
| `OSInit` starts the disc drive | no | yes | yes | yes |
| Sound library | MusyX | MusyX, and CRI ADX | AX, and CRI ADX | AX, and CRI ADX |
| DSP microcode | 0x19E0 bytes, SHA-256 `be04d4ee...` | the same | 0x1F20 bytes, `fcbb3a80...` | the same as GX |
| Hardware disc streams | yes | yes (two party games) | none found | none found |
| Players' input | PAD | PAD | PAD | the cabinet's I/O board |
| REL modules lifted | 11 | 20 | 15 | 15 |

F-Zero GX and AX build a page table at start-up. With a console's 24 MB it maps nothing; the native builds the empty table and stops if a game asks for the mapped mode. GX's main module then maps one window of its own, 24 KB at 0x23800000, onto a table it keeps in MEM1 (`game_MapPages`, `game_ProtectPages` in `os.cpp`). A host's pages can be larger than 4 KB, so the window is a write-protected copy, taken when it is mapped and again when the game has filled the table in.

## The command FIFO

These games fill one graphics FIFO while the GPU reads the other, and link them only by swapping. `gpu.cpp` therefore keeps the graphics processor's FIFO apart from the CPU's: when reading is switched on it decodes from the read pointer over the recorded distance, round the FIFO's end. A FIFO breakpoint stops the program by name; none was found in the four games' GX code.

What the GPU is pointed at outside MEM1 (a stale array, matrix, texture, palette or copy address) is left out, or read as zeros for a vertex array, and said in the log once for each kind. Writes to the EFB by the CPU are let go the same way.

A copy of the picture into a texture stays on the GPU. In memory it leaves a mark in its rows (zeros, but for the last byte of each 32; `texture.cpp`, `leave_mark`), and counts while that is there: a texture the game puts there again is seen, also with the very bytes that were there before the copy.

Known to be missing in the renderer, each with a log line where it can be seen: zfreeze, palettes over copies of the frame buffer, and copies used at another size than they were made. Copies with a stride of their own, and writing copies back to the game's memory, are missing too. Whether a game needs any of them is not known yet.

## Sound

The two Monkey Ball games share one DSP microcode, and the two F-Zero games another. Both belong to the AX family, as Billy Hatcher's does. F-Zero's has a native C++ version, checked against the lifted one over random command lists (`QILIN_DSP_DOLS`, with your own DOLs); `AVF_AX=lifted` runs the lifted one instead. Monkey Ball's runs lifted.

- The DSP ROM's resampling filters aren't used or needed. The project makes its own, so Monkey Ball's voices won't match a console bit for bit.
- Hardware disc streams (`.adp`) are decoded by `flipper/src/disc_stream.hpp` and mixed with the DSP's output.

## Hand-written maths

All four games' maths library branches into the shared tails of neighbouring functions, and tests the class of the last floating-point result through `mcrfs`. The lifter gives each function its own copy of the blocks it shares, and computes the class from the operation that made it. The locked cache is ordinary memory to lifted code, and its DMA is done at once.

## Switches the lifter can't read

A `bctr` that jumps to an address loaded by index, and whose table isn't found, is lifted as a `switch` over every place in the function that a word of data points to, and as a call for any other address (`cfg.cpp`, `catch_unread_switches`); it is named in build.log. Where all those places are functions of their own that don't come back to the jump, it stays a call through a table of functions. The four discs have none that isn't read.

## F-Zero AX's arcade board

The Triforce's media board, JVS cabinet board, wheel motor, card reader and backup memory are stood in for by `flipper/src/triforce/`, below the game's own arcade library, which stays lifted. [triforce.md](triforce.md) has the packets, the controls and what isn't known. The media board answers as "none", so no program is sent to it and the network code, which only linked cabinets use, isn't started.

## The console's font

The boot ROM's font is replaced by Dolphin's Western and Japanese replacement fonts (made from Droid Sans, Apache-2.0), fetched at configure time by commit and SHA-256. `__OSReadROM` serves the two font windows and refuses reads outside them. Nintendo's ROM is never used.

## EFB depth peeks

A game can read the embedded frame buffer's depth with the CPU (GXPeekZ: reads at `0xC8400000 | y << 12 | x << 2`), usually to test whether something is hidden. The renderer draws on the GPU, a frame or two behind the game, so while the game peeks the recorder asks the renderer to keep a frame's depth, at the console's 640x528, readable by the CPU (`texture.hpp`'s `peek_z`); the peek answers from the newest frame kept. Before one is kept, and in `--headless` runs where nothing is drawn, the answer is "far" (nothing in front), and the log says so once. Writes to the EFB's depth stop the program.

## Host

`host/` is the platform layer shared with the other Qilin recomps: the window and input through SDL3, Vulkan presentation with the picture's passes (scaling, SMAA, FSR 1, a CRT look), captures, sound output and the per-user data folder. The settings menu (Dear ImGui) and `<game>.ini` are `flipper/src/menu.cpp` and `settings.cpp`.

Nothing about the sound device stops the game (`host/src/audio.cpp`). With no device or no sound system it plays silently and `keep_playing` looks again every few seconds; a device that stops asking for sound for a second (unplugged) is given up for the system's default; and an error from SDL on the running stream (queuing samples, a change of rate, speed or volume) counts as the device lost, the sound going nowhere until a device is opened again, within half a second.

After a lost graphics device (`draw_again` in `main.cpp`) the window, the device and the renderer are made anew. The controllers stay open meanwhile (`Display::leave_pads`): SDL's gamepad part goes on while the window is made anew, and the next display takes them over with their ids, in the order the players joined.

On iPadOS and iOS (`QILIN_IOS`, only the iOS kit) the same runtime runs as an app: the disc image comes from the app's Documents, MoltenVK is linked in statically, and the main loop runs on a 16 MB stack of its own (`host/src/ios.cpp`). On Android (`QILIN_ANDROID`) the kit builds the lifted code on the phone or on a PC. These sides came with the seed. They have not been run with any of these four games.

An app sent to the background stops drawing, sound and input at once, and its game parks at the next retrace. If the game is in the middle of a save, it goes on without a picture until the save is done, three seconds at most, and parks then; a card write still under way is made whole, and F-Zero AX's files are written. When that happens is decided in `flipper/src/background.hpp`, which is tested on a PC. What `main.cpp` does with it, and the time asked of iPadOS for it (`background_time` in `host/src/ios.cpp`), has not been tried on a device.

The shaders are committed as SPIR-V word arrays (`flipper/src/shaders.inc`, `host/src/shaders.inc`, `host/src/post_shaders.inc`), so building needs no shader compiler. After changing a shader, `python tools/build_shaders.py` rebuilds them from the GLSL beside them (`--only flipper/src/shaders.inc` for one file); it needs glslang 15.1.0, the version that compiled the committed SPIR-V (on the PATH, named by `--compiler`, or built with `-DQILIN_SHADER_COMPILER=ON`, target `qilin_shader_compiler`). `--check` (CI) fails when a header's recorded hash of its sources no longer matches them.

## FSR 3

AMD FidelityFX Super Resolution 3.1.6's temporal upscaler and frame generation (`third_party/fsr3`, MIT; the FidelityFX SDK v2.4.0) on the 3D scene, before the effects that copy the EFB and the HUD (`flipper/src/fsr3/`, `Renderer::set_fsr3`; `<game>.ini`'s `fsr3 = off | native | quality | balanced | performance` and `fsr3_frame_generation`; off by default). Native draws the scene at the render resolution and FSR 3 only anti-aliases it; the others draw it 1.5, 1.7 or 2 times smaller and FSR 3 upscales it.

- **When.** The scene FSR 3 is given must have at least twice the console's lines: native needs render resolution 2x, quality 3x, balanced and performance 4x (`fsr3_min_scale`). The menu greys the modes the render resolution in use doesn't allow, saying how high to raise it; below that MSAA is used as chosen. FSR 3 takes MSAA's place and works at the game's own frame rate only (with pictures between frames, MSAA is used). Frame generation also wants a display of 90 Hz or more.
- **The scene** runs from a frame's first packet to its last depth-tested triangle draw under a perspective projection (`interp::scene_state`). It is drawn moved by AMD's Halton jitter and, upscaling, at the render size in the EFB's top left: viewports, scissors, the copies' clears and sources alike (`efb_rect`, `scene_viewport`, `copy`). A frame with no such draw (menus, movies) is drawn as it is.
- **The camera.** The projection is GX's, from the XF projection registers of the scene's last draw: near and far from its depth terms, the vertical field of view from its y scale.
- **Motion vectors.** The camera is in every position matrix, so the camera's motion and each thing's are found alike: last frame's matrices are paired with this frame's by the tags of the pictures between frames (`interp::Blender::pair`, then `place` at phase 0, laid out as a picture between frames has them in `Slot::before`). Each draw of the scene that writes depth is drawn again into the motion image, placed by this frame's matrices exactly as `gx.vert` places it and by last frame's (`fsr3_object_motion.vert`, `.frag`; `tools/gen/fsr3_motion_spirv.sh`).
- **The end of the scene.** The depth is kept at the render size, the motion drawn, the upscaler writes the whole EFB (upscaling, the depth is scaled up by a blit), and the rest of the frame is drawn as ever. The history restarts on a scene's first frame, a size change, nothing paired, or a camera cut.
- **Frame generation:** the upscaler's output is kept as the frame without the HUD and the EFB at the copy to the frame buffer as the one with it; FSR 3 makes the frame halfway, its copy to the frame buffer is made too, and `main.cpp` shows it a refresh before the frame's own (`Renderer::take_made`).
- **Limits.** Upscaling needs a depth format that can be blitted and no stencil beside it; otherwise every mode is native. Draws that don't write depth get the motion of what is behind them. The CPU's depth peeks (`Frame::z_at`) inside the scene read the smaller picture when upscaling. `AVF_FSR3_LOG=1` logs FSR 3's counts every 600 frames with a scene.

## Limits of the enhancements

Wider pictures, HUD placement and pictures between frames were written for Billy Hatcher and depend on places in a game's own code. They stay off in a game until its `game_*` places are found and checked. Super Monkey Ball (GMBE8P) and Super Monkey Ball 2 (GM2E8P) have them: their places are in `recomp/src/builds_gmbe8p.inc` and `builds_gm2e8p.inc`, their hooks in `flipper/games/monkeyball_cameras.hpp`, with what differs between the two in `supermonkeyball.cpp` and `supermonkeyball2.cpp`. F-Zero GX (GFZE01) and F-Zero AX (GFZJ8P) have theirs in `builds_gfze01.inc` and `builds_gfzj8p.inc`, with shared hooks in `flipper/games/fzero_cameras.hpp`. Those two games have a wide picture of their own, laid out for 16:9, menus included (GX's Options screen sets it; in AX nothing does): this port turns it on for a picture of 16:9 or more, shows it at 16:9 (`enhance::set_own_shape`) and widens only the race views beyond that. Super Monkey Ball's select menus stay 4:3, being flat drawings that its 3D characters must line up with.

## Checks

- **CI** (`.github/workflows/ci.yml`) builds and tests everything that needs no disc: GCC 14 and Clang 19 on Linux x86-64 and ARM64, macOS on both processors, Windows with Visual Studio and with LLVM-MinGW, AddressSanitizer with UndefinedBehaviorSanitizer (GCC 14 for everything; Clang 19 for what needs no graphics), ThreadSanitizer, the lifted code's tests with AVX2, and the probe.
- **No game data.** `.github/scripts/check_no_game_data.py` looks at every file of every commit, by name and by content: disc images, DOLs, RELs, game formats, archives, keys, lifted code, any binary not listed in it, and text over 1 MiB. `--worktree` checks the files on disk before a commit.
- **With a disc**, `<program>_identify` and `<program>_build_test` are added to CTest.

## Releases

A tag `v<X.Y.Z>` makes a release, one for the four games. `X.Y.Z` must be the version in `CMakeLists.txt`: every job that packages asks `tools/player-kit/version.sh`, which stops where the two differ. Give the version its section in `CHANGELOG.md` first, and tag a commit whose CI is green: nothing in the workflows checks that.

| Workflow | Puts on the release's page |
|---|---|
| `player-kit.yml` | makes the page (its text is `release-notes.sh`'s) with the Windows zip, the two Linux tarballs, the Mac dmg and the zip the launcher's updater takes. A download is added only when all its jobs passed, the Intel Mac's check too. One that failed is named, and the others are released without it: rerun its job, then `release` |
| `android-apk.yml` | adds the APK, after its self-test in an emulator |

**The APK needs a release key**, kept as four secrets of the repository: `QILIN_ANDROID_KEYSTORE` (the keystore in Base64), `QILIN_ANDROID_KEYSTORE_PASSWORD`, `QILIN_ANDROID_KEY_ALIAS` and `QILIN_ANDROID_KEY_PASSWORD`. Without all four a tag gets no APK: `android-apk.yml` stops in its first minute and names the missing ones, and the other downloads are released all the same. Once they are there, rerunning it for the tag adds the APK. The key can't be changed after the first release: Android refuses an update signed with another one, and removing the app removes its discs, games and saves. So it needs a copy kept somewhere safe.

Started by hand, both workflows build the same files and keep them as artifacts, as does `player-kit-android.yml` with the kit for a phone's build on a PC. An APK made that way, or by a push to an `android/` branch, is signed with the throwaway debug key of the computer that built it: Android installs no unsigned app, and a build signed on another computer installs only after the first is uninstalled.
