# AV-Flipper development handoff

Resume AV-Flipper from commit [`ddb4352`](https://github.com/Qilin1066/AV-Flipper--QilinRecomp/commit/ddb4352901f5c613256d9c9fe44860d82ea97a9a). The goal is a single native C++23 project with a Vulkan 1.3 renderer, using ahead-of-time translation of the user's own GameCube and Triforce disc executables. Preserve the existing native probe as a reproducible way to prove progress. Build and validate against local images and keep the images, extracted DOLs, generated game code, and binaries out of Git.

## Where development stopped

All four supplied DOLs translated, compiled, and linked on Windows. Each ran through early boot and changed physical MEM1 backing in all 14 defined low-prefix Gekko exception vector slots. Native dispatch of the installed handlers still needs implementation. All four titles currently stop before a title screen. The Vulkan checks render original offscreen fixtures. A game-driven scanout and rendering path still needs implementation.

| Title | Local case | Entry point | Latest verified stop |
| --- | --- | --- | --- |
| Super Monkey Ball USA `GMBE8P` | `GMBE8P-pi` | `0x80003100` | EXI channel 0 device-select write at `0xCC006800` |
| Super Monkey Ball 2 USA `GM2E8P` | `GM2E8P-pi` | `0x80003140` | Starts its first SI controller command, then reaches the EXI device-select write at `0xCC006800` |
| F-Zero GX USA `GFZE01` | `GFZE01-pi` | `0x80003154` | Passes the empty Serial Port 1 diagnostic profile and stops at DI configuration read `0xCC006024` |
| F-Zero AX supplied executable `GFZJ8P` | `GFZJ8P-pi` | `0x80003154` | Passes the same opt-in diagnostic profile and stops at DI configuration read `0xCC006024` |

The original workspace was `D:\Recompilation Projects\AV-Flipper project\AV-Flipper--QilinRecomp` with images in sibling `../ROMs`. The three retail USA ZIPs contain RVZ images. Both AX files are labeled Rev E and contain the same DOL. Their internal titles differ, so the DOL ID identifies the executable family only. The requested arcade catalog codes and revision letters still need independent verification. Rev C and D media were absent from the supplied directory.

The verified case folders are under the ignored `build/local-recomp/` directory on the original machine. Inspect `build.json` for the input hash and tool binary hash, `lift.log` for lifted functions and stubs, and `probe.log` for the guest trap, registers, instruction count, and vector evidence. Those folders must be regenerated on a fresh clone.

| DOL | SHA-256 |
| --- | --- |
| `GMBE8P` | `0689361ba7c7abbd3e62e387182052a25975e29d10aaf5bf85dd1bfc2123e324` |
| `GM2E8P` | `06f5875c39ebfb5548ce4c069a9abb76ae41aa010650d654d990d16f495fa91f` |
| `GFZE01` | `46cae7e7ef551ccd628d2bb2fddb30fa9216b2dbb98a0fcf6e48618d8a92c9a8` |
| `GFZJ8P` | `76ef377c246685a80f537ab395aa7092d30db95dedbe351791f98471a1bfbd6a` |

## Code map

- [`tools/media.py`](tools/media.py) inventories images and validates disc filesystems and DOL layouts. [`tools/aot.py`](tools/aot.py) extracts local DOLs and supplies original code-generation fixtures.
- [`tools/recompile.py`](tools/recompile.py) provides `prepare`, `build`, `probe`, and `suite`. It verifies the DOL hash before native build and probe. Suite case names must be new. Use `build` or `probe` to reuse an existing case.
- [`src/dol.cpp`](src/dol.cpp), [`src/guest_memory.cpp`](src/guest_memory.cpp), and [`src/guest_bus.cpp`](src/guest_bus.cpp) provide DOL loading, big-endian RAM, and checked RAM and MMIO mappings.
- [`tools/local_recomp/entry_probe.cpp`](tools/local_recomp/entry_probe.cpp) composes the patched Qilin runtime with Flipper devices. The Qilin adapters forward MMIO and share modeled ticks between the caches and opted-in peripherals.
- [`tools/local_recomp`](tools/local_recomp) contains the L1 data and unified L2 models, the physical vector snapshot, and scoped PI, MI, DSP, audio, EXI, SI, and VI models. The probe supports a halted DSP, a stopped audio stream, and nominal read-only VI clock selection.
- [`src/vulkan_probe.cpp`](src/vulkan_probe.cpp) exercises Vulkan 1.3 dynamic rendering, pixel readback, and optional PPM export using checked-in original shaders.

## Toolchain and reproduction

Use Python 3.11 or later, CMake 3.25 or later, a C++23 compiler, and a Vulkan loader and driver for the render tests. On Windows the original builds used MSVC. The Qilin patch stack targets `11a7365659674670691bacab2f652c2e18a5e235`. Apply the [README patch order](README.md#compile-a-local-disc-executable) in an isolated Qilin checkout. Configure it with `-DQILIN_HOST=OFF` and build the `qilin` target in Release mode. Use the executable together with that checkout's `runtime/include`. The original matching pair was under `build/local-qilin-context/`.

Example using the existing local SMB2 case from the repository root:

```powershell
$common = @('--checked-code', '--memory-interface', '--dsp-control', '--audio-control')
python tools/recompile.py probe GM2E8P-pi @common --exi-control --video-clock 27 --disconnected-controllers --gamecube-video ntsc --timeout 30
```

For a fresh SMB2 case, point `$qilin`, `$runtime`, and `$reader` to the matching Qilin executable, its runtime headers, and a local DolphinTool. Run:

```powershell
$common = @('--checked-code', '--memory-interface', '--dsp-control', '--audio-control')
python tools/recompile.py suite 'GM2E8P-repro=../ROMs/Super Monkey Ball 2 (USA).zip' --qilin $qilin --runtime-include $runtime --dolphin-tool $reader --parallel 1 --jobs 1 --compact @common --exi-control --video-clock 27 --disconnected-controllers --gamecube-video ntsc --timeout 30
```

For GX and the supplied AX diagnostic, use `--empty-serial-port --disconnected-controllers` with the common flags. The GX run also used `--video-clock 27 --gamecube-video ntsc`. The AX run used the default low-memory initialization. The empty-port and disconnected-controller flags attach PI and the timed cache path. Empty EXI readback follows the stated emulator compatibility profile and SI timeout timing is approximate. Keep those assumptions explicit when comparing results with original hardware or verifying arcade behavior.

For separate `prepare` calls, pass `--l2-timing` for a checked or timed probe. Large Windows builds have hit compiler heap exhaustion and disk-full link failures. Use `--jobs 1 --compact` and keep enough working space for generated source, objects and both linked executables. Rebuilding a probe-only source change can reuse the lifted code if the Qilin executable and runtime headers are unchanged.

## Verification and next work

The latest local verification passed 21 CTest checks, 16 Python tests, the checked-code and PI native fixture suites, the original SI and EXI native transfer fixtures, and direct L2, time-base, checked-fetch and serial-control regressions. GitHub Actions also [passed for the baseline commit](https://github.com/Qilin1066/AV-Flipper--QilinRecomp/actions/runs/50893393490).

```powershell
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel 1
ctest --test-dir build -C Release --output-on-failure
$env:AV_FLIPPER_NATIVE_DOL = (Resolve-Path build/Release/av-flipper-dol.exe).Path
python -m unittest discover -s tests
python tools/local_recomp/check_disconnected_si.py --qilin $qilin --runtime-include $runtime
python tools/local_recomp/check_empty_exi.py --qilin $qilin --runtime-include $runtime
```

1. Reproduce one supplied-case trap from the baseline. Keep its original DOL hash and probe log so a new result shows measurable guest progress.
2. Preserve the native fetched-word check, especially stale L1 instruction lines and invalidation. Keep unsupported device operations trapping. Extend only verified hardware behavior and leave protected firmware access and media protections intact.
3. For an independent CPU milestone, validate exception entry and return on a synthetic DOL. Current work covers supervisor SPRG and SRR register access, vector installation in backing memory, and modeled PI interrupt lines. The native catalog still needs verified dispatch of installed vector instructions and resumption at the saved guest PC.
4. For an independent graphics milestone, feed original synthetic guest display data through a documented guest-to-Vulkan path and verify readback. Treat the current Vulkan triangle checks and each title's first real frame as distinct milestones.
5. Run the focused synthetic test and the relevant local DOL probe after each milestone. Update the exact first unsupported operation and distinguish native boot progress from gameplay validation. The project is unfinished and the user's 1,000-task target remains open.
