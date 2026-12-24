# Sources, licences and what may be published

## Where the code came from

- **The runtime, recompiler, disc reader, host layer, launcher and player kit** (`flipper/`, `recomp/`, `disc/`, `runtime/`, `host/`, `tools/` apart from the probe's) are Billy Hatcher QilinRecomp's, version 0.5.4, by the same author, taken into this repository on 22 December 2026. The namespace and variables were renamed (`avf`, `AVF_*`) and the code adapted to four games.
- Later fixes to the disc reader, the host layer (sound, display, controllers), the saves, the settings menu, the Android importer and the packaging scripts were brought over on 23 December 2026 from Billy Hatcher QilinRecomp `c50b295`, Mario Kart: Double Dash!! QilinRecomp (`0204245`, `2222cf5`) and WiiSports-WiiPlay QilinRecomp (`ceeb23f`), by the same author.
- Billy Hatcher QilinRecomp was itself seeded from [Mario Kart: Double Dash!! QilinRecomp](https://github.com/Qilin1066/MarioKartDD--QilinRecomp): the disc reader, lifter, runtime and launcher at revision `2722d51`, the game runtime and host layer at `ef0772d`, and the Android kit at `318b410`. The message queues, mutexes, semaphores and other OS routines that Billy Hatcher lacks were ported here from the same project.
- The way several games share one runtime and one download follows the author's WiiSports-WiiPlay QilinRecomp and Toy Commander QilinRecomp.
- **The hardware probe** (`src/`, `tests/`, `tools/local_recomp/`, `tools/media.py`, `aot.py`, `recompile.py`) is this project's earlier work. Its sources for hardware behaviour are cited in [probe.md](probe.md).

## Where names and addresses came from

Addresses, sizes, hashes and names are facts about the discs. They were found by reading each game's `main.dol` and modules, and every place in the tables is checked against the game's own code (`verify_build`).

| Source | Licence | Used for |
|---|---|---|
| [BillyHatcherDecomp](https://github.com/notsofunny2k/BillyHatcherDecomp) (notsofunny2k) | CC0-1.0 | the SDK names of `GEZE8P`, whose code shapes find candidates in the other games |
| [fzgx](https://github.com/nkhoit/fzgx) (nkhoit), commit `6025590f` | CC0-1.0 | F-Zero GX: candidate names, confirmed in the code. Its `main.dol` is the same as this project's |
| [smb-decomp](https://github.com/camthesaxman/smb-decomp) (camthesaxman), commit `5cd6ffcc` | **no licence file** | Super Monkey Ball: names, addresses and how a few routines behave, as facts only. No code or text was copied. Its `main.dol` and modules are the same as this project's |
| [mkb2-decomp](https://github.com/ComplexPlane/mkb2-decomp) (ComplexPlane), commit `4fff098d` | CC0-1.0 | looked at for Super Monkey Ball 2; it describes another `main.dol`, and no address was taken from it |
| Mario Kart: Double Dash!! QilinRecomp's symbols | the author's | SDK names for Super Monkey Ball 2 and F-Zero AX |
| Dolphin's old `GFZE01` map; SMB2PracticeMod (GPL-3.0) | GPL | seen to exist, not used |

The shapes of the four known builds (`recomp/src/shapes_*.inc`) are hashes and addresses made from the author's own discs by `qilin shapes`. No disc, code or map of another region was used.

F-Zero AX has no public map known to this project: its places come from code shapes and reading. Its arcade protocols were read from the game's code, with the published JVS (JAMMA Video) standard for the command set. No firmware, key or start-up program of the arcade board was used or opened.

The disc-stream audio format's constants are the widely published ones, and the DSP's resampling filters are the project's own, computed from a windowed sinc.

Hardware facts (registers, command formats, timings) were checked against [YAGCD](https://www.gc-forever.com/yagcd/) and [Dolphin](https://github.com/dolphin-emu/dolphin)'s hardware models: facts only, except where the next section names other places. The REL format was cross-checked against [decomp-toolkit](https://github.com/encounter/decomp-toolkit)'s reader.

## Third-party material in the source

- **AMD FidelityFX Super Resolution 3.1.6**, from the [FidelityFX SDK v2.4.0](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) (MIT, `third_party/fsr3/LICENSE.txt`): its shaders as SPIR-V (`flipper/src/fsr3/*_spirv.inc`, made by `tools/fsr3_sdk.py`) and its host logic, ported in `flipper/src/fsr3/`.
- **SMAA** (MIT) and **AMD FidelityFX FSR 1** (MIT), in compiled form in `host/src/post_shaders.inc`; the sources are pinned in `host/shaders/post/third_party.txt`.
- **The processor's estimates of 1/x and 1/√x** (`fres`, `frsqrte`, `ps_res`, `ps_rsqrte`) in `runtime/include/qilin/rt/cpu.hpp` are this project's own code, written on 22 December 2026 to replace code adapted from Dolphin. The special cases and accuracy are from IBM's *PowerPC 750CL RISC Microprocessor User's Manual* (preliminary version 1.0, 2007). The 64 line segments are computed at compile time as best straight-line fits. How those fits are rounded and divided was worked out by comparing them with the values in Andrew Church's [PowerPC 750CL tests](https://achurch.org/cpu-tests/ppc750cl.s), and all 64 are the same.
- **The rest of the floating point and the divisions** (`divw`, `divwu`; NaN selection, NI flushing, rounding to single, `fadd` to `fnmsub`, `fctiw`, the compares, `lfs`, `psq_l` and `psq_st`) in the same file were written anew on 24 December 2026 from a specification in words, by a writer who had not seen the old functions or Dolphin's source. The sources are IBM's *PowerPC 750CL User's Manual* and *The Programming Environments*, IEEE 754 and Andrew Church's tests. Where none of them settles a point, the result is the one the old code gave, and the comment says "observed". Compared on hundreds of millions of cases, one result changed: `psq_st` of a NaN to an integer type stores the end of the type's range on the NaN's side, as the manual and the tests have it, where it stored 0.
- **Andrew Church's PowerPC 750CL tests** ("No copyright is claimed on this file"): the segment values and individual results in `recomp/tests/tests.cpp` and `recomp/tests/fp/fp_check.py`. The file says its routine was validated on a real Espresso, the Wii U's 750CL-compatible processor. It doesn't say how its author obtained the segment values.

- **The GX shaders** (`flipper/shaders/gx.vert`, `gx.frag`, `state.glsl`, `flipper/src/fsr3/fsr3_object_motion.vert`), **`kLogicBlend`** in `flipper/src/renderer.cpp`, and `store_single`, `store_single_ftz`, `load_single_nan`, `round25`, `madd_single` and their helpers in `runtime/include/qilin/rt/cpu.hpp` were written anew on 22 December 2026, to replace versions that appeared to be adapted from Dolphin. They were written from a specification of the hardware's behaviour, by an author who had not opened the old versions or Dolphin's source. The specification's sources: YAGCD, libogc's `gx.h` and `gx.c` (zlib licence), Nintendo's patents (US 6,580,430, 6,636,214, 6,639,595, 6,664,958, 6,697,074, 7,002,591, 7,034,828, 7,061,502, 7,071,945, 7,176,919 and 7,307,640), IBM's 750CL manual, and Andrew Church's tests. Where no such source settles a point, it keeps what the old shaders were seen to do.

- **A second set was rewritten the same way** on 23 December 2026: `viewport_and_scissor`, `build_lights`, the pixel-centre, depth-range and fog terms in `flipper/src/recorder.cpp`; `flipper/shaders/copy.frag`; and the address arithmetic, the rounding of the product's low word and the accelerator's sample reading in `host/src/dsp_core.hpp` and `dsp_core.cpp`. Its specification adds Nintendo's US 7,184,059 as a source. The writer of the first set had seen the old pixel-centre and fog terms while working on it, so another one, who had seen none of the old code, wrote those two and `copy.frag`.

- **Corrected on 24 December 2026** in both sets, with the author's own code from Billy Hatcher QilinRecomp, from the same kind of specification: the order of fog and dither, mirrored viewports, 16-bit depth copied as format 11, the indirect matrix's scale (six bits), `utcLod` (both libogc's `GX_SetIndTexMtx` and `GX_SetTevIndirect`), the Z texture's stage (US 6,664,958) and the gamma of frame buffer copies only (libogc). That the dither comes after the fog is a decision for all of the author's projects; no public source settles it.
- **The fog's range adjustment** was corrected the same day (`range_adjustment` in `gx.frag`, the fog's terms in `recorder.cpp`): its ten registers are factors for 32 to 320 pixels from the centre column, as US 6,580,430 and libogc's `GX_InitFogAdjTable` have it. The reading it replaces was the earlier version's, and the sources contradict it.

**Reviewed on 23 December 2026.** The other comments that name Dolphin were read, with the code around them, and judged to cite a fact about the hardware or a file format, not to mark adapted code. That is a judgement: Dolphin's source was not opened for it, and code without such a comment was not searched line by line.

**A third set was written anew** on 24 December 2026, from a specification in words, by a writer who opened neither the text it replaces nor any emulator's source:

- **The mixers of the DSP's ROM** (`Core::run_rom_mixer` in `host/src/dsp_core.cpp`), whose origin nobody had recorded: from what the AX microcodes of three games pass to them and use afterwards. The ROM isn't in this project. That the sum is rounded toward minus infinity, and its 24 bits, are known only from the earlier version.
- **The DSP's boot and control** (`flipper/src/dsp.cpp`: the control register, the ROM's loader and its greeting, the entry for a switch of tasks): from libogc's `dsp.c` and `system.c` (zlib licence) and the games' own code. How long the init code bit stays set is this project's choice, as the code only waits for it to clear. The interrupt bit reading 1 until the microcode takes it, and data memory being kept over a switch of tasks, are known only from the earlier version.
- **The step of the DSP's address registers in a ring that isn't a power of two long:** corrected. One case is known, from the Wii's sound microcode: five words at `0D03` to `0D07`, after which `0D03` comes again. Steps backward or by an index in such a ring are this project's extension of it.

Unsettled: 8-bit PCM samples are read as unsigned here and as signed in Billy Hatcher QilinRecomp. At the usual gain both give the same sound.

## File formats

The readers of archives and disc images in `disc/` were written here. What they know of the formats comes from:

| Format | Source |
|---|---|
| `.7z`, LZMA, LZMA2 | `7zFormat.txt` and the LZMA specification in the LZMA SDK (public domain) |
| `.xz` | the .xz file format (public domain) |
| `.gz`, deflate | RFC 1952 and RFC 1951 |
| `.zip`, deflate64 | PKWARE's APPNOTE |
| NKit's first format | its author's description of it (the GBAtemp wiki's page NKit/NKitFormat) |
| `.tgc` | the field names in the `nod` library's reader (MIT or Apache-2.0); no code was taken |
| `.chd`, to name it only | libchdr's `chd.h` (BSD-3-Clause) |

The NKit and `.tgc` readers have been tested with images the tests make, not with real ones.

## Fetched when configuring

CMake fetches these at pinned versions. None is copied into the repository.

| What | Version | Licence |
|---|---|---|
| [SDL3](https://github.com/libsdl-org/SDL) | `release-3.4.20` | zlib |
| [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) | `vulkan-sdk-1.4.363.0` | Apache-2.0 and MIT |
| [volk](https://github.com/zeux/volk) | `vulkan-sdk-1.4.363.0` | MIT |
| [Dear ImGui](https://github.com/ocornut/imgui) | `c1aaac65` | MIT |
| [libchdr](https://github.com/rtissera/libchdr) 0.3.0, for the decompressors it bundles | `93d8c239` | BSD-3-Clause; LZMA SDK public domain, miniz, zstd BSD |
| [bzip2](https://sourceware.org/bzip2/) | 1.0.8 | bzip2's |
| Dolphin's replacement console fonts, made from Droid Sans | see `flipper/flipper.cmake` | Apache-2.0 |
| [glslang](https://github.com/KhronosGroup/glslang), only with `QILIN_SHADER_COMPILER` | 15.1.0 | its own, several |

The downloads also bundle a compiler (LLVM-MinGW on Windows, zig on Linux and Android) and, on the Mac, MoltenVK (Apache-2.0). Their versions and SHA-256 values are in `.github/workflows/`, and `tools/player-kit/licences.sh` collects the licence texts.

## What may be published

- **Fine:** this project's source, made-up test inputs, documentation, addresses, sizes, hashes, plans, and names that are facts.
- **Never:** disc images, `main.dol`, modules, files or pictures from a game, disassembly listings, lifted code or programs built from it, keys, console or arcade firmware, SDK files.

CI builds without a disc and uses made-up inputs only. `.github/scripts/check_no_game_data.py` fails it when any commit holds such a file, or a binary nobody listed. Run it with `--worktree` before committing.

Anyone adding work from elsewhere names the source and its licence here and keeps its notices.
