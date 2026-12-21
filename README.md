# AV-Flipper QilinRecomp

This checkout contains development tools for inspecting local GameCube and Triforce images, testing ahead-of-time PowerPC code generation in C++23, and checking a Vulkan 1.3 device. It has no playable game builds. The repository contains original tooling and synthetic test inputs. Disc images and temporary executables stay local.

See the [development handoff](AI_HANDOFF.md) for the verified baseline, probe commands, and remaining runtime work.

## Target images

| Title | Platform | Recognized releases |
| --- | --- | --- |
| Super Monkey Ball | GameCube | North America `GMBE8P`, Japan `GMBJ8P`, PAL `GMBP8P` |
| Super Monkey Ball 2 | GameCube | North America `GM2E8P`, Japan `GM2J8P`, PAL `GM2P8P` |
| F-Zero GX | GameCube | North America `GFZE01`, Japan `GFZJ01`, PAL `GFZP01` |
| F-Zero AX | Triforce | `GDT-0004` / `GDT-0006`, Rev C/D/E |

## Inspect your local images

Run from the repository root with Python 3.11 or later. The example uses the sibling `ROMs` directory next to this checkout.

```powershell
py -3 tools/media.py ../ROMs
py -3 tools/media.py ../ROMs --json
```

A matching disc header identifies the disc family. The inventory reports the header revision for every recognized GameCube ID. For compressed images, the inventory checks metadata. Triforce arcade revision letters require independent evidence.

Add `--validate-filesystem` to check raw disc filesystem bounds, name offsets and directory nesting. To check RVZ or WIA in the same run, pass `--dolphin-tool` or an RVZ/WIA-capable `--disc-tool`. DolphinTool uses temporary space for a full ISO and, for ZIP inputs, the compressed member. The command exits with a failure status if any requested validation cannot complete.

```sh
python tools/media.py ../ROMs --validate-filesystem --dolphin-tool /path/to/DolphinTool
```

The supplied GameCube ZIPs contain RVZ images with the three requested USA IDs. Both supplied AX image filenames say Rev E and their DOLs have the same SHA-256. The ISO's internal title is `F-Zero AX` and the ZIP member's internal title is `VirtuaStriker2002`. The catalog code and revision letter remain unverified. The supplied directory has no AX files labeled Rev C or D.

## Check Vulkan 1.3

Configure with CMake 3.25 or later and a C++23 compiler. On Windows, use Visual Studio Build Tools with the C++ workload. Running the test requires a Vulkan loader and driver. It uses Vulkan 1.3 dynamic rendering to draw a triangle into a 4 × 4 offscreen image, then verifies six green triangle pixels and ten magenta background pixels.

```powershell
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

The build uses the checked-in SPIR-V generated from the original GLSL in `src/shaders`. To regenerate the header after editing the shaders, run `python src/shaders/generate.py --compiler /path/to/glslangValidator`.

## Load a DOL into native memory

`av-flipper-dol` loads an original or homebrew PowerPC DOL into a C++23 memory buffer using the standard 24 MiB GameCube memory window at `0x80000000`. It checks section ranges and the entry point, copies initialized sections, zeros uninitialized memory covered by BSS, and prints the guest entry address.

```powershell
.\build\Release\av-flipper-dol.exe .\your-homebrew.dol
py -3 tools/media.py --inspect-dol .\your-homebrew.dol --json
```

## Check ahead-of-time code generation

The smoke test uses an external Qilin recompiler and its matching `runtime/include` directory from an existing local checkout. It generates three original PowerPC DOLs, lifts them to C++, compiles them with a GCC- or Clang-compatible C++23 driver, and checks the results. The fixtures cover arithmetic and wraparound, signed branches, a loop, a function call that preserves the link register, and big-endian loads and stores. The memory fixture loads initialized data from the same DOL and checks that BSS is zero before the generated code writes to it. All generated files live in a temporary directory.

```sh
python tools/aot.py --qilin /path/to/qilin smoke \
  --runtime-include /path/to/qilin-checkout/runtime/include --cxx clang++
```

Pass `--loader /path/to/av-flipper-dol` to check all three fixtures with the native CLI before lifting.

Pass `--vulkan /path/to/av-flipper-vulkan` to run the full graphics check. The guest-memory fixture stores two RGBA colors. The Vulkan probe uses those colors for the background and triangle and checks the resulting pixels against the guest output.

The fixture reads from mapped RAM and writes to a callback-backed output device. The address bus validates each complete access before dispatching it to RAM or a device. The host copies the output to a readback buffer through a checked RAM transfer.

### Build and rerun the original demo

```sh
python tools/aot.py --qilin /path/to/qilin build-demo build/av-flipper-demo \
  --runtime-include /path/to/qilin-checkout/runtime/include --cxx clang++
python tools/aot.py run-demo build/av-flipper-demo \
  --vulkan build/av-flipper-vulkan --output build/demo.ppm --trace build/demo-trace.json
```

The first command writes a native executable. Later runs use that executable and the Vulkan probe. On Windows with a Visual Studio build, use paths such as `build/Release/av-flipper-demo.exe` and `build/Release/av-flipper-vulkan.exe`. The optional frame and trace outputs require new paths. The JSON trace lists each completed guest read and write with its address, access width in bytes, and value in execution order.

To classify words in the executable's text sections, use `coverage`. For RVZ or WIA, pass `--dolphin-tool` or an RVZ/WIA-capable `--disc-tool`. The tools remove temporary copies when they finish.

```sh
python tools/aot.py --qilin /path/to/qilin coverage \
  --dolphin-tool /path/to/DolphinTool "../ROMs/Super Monkey Ball (USA).zip"
```

Coverage exits with code 3 when Qilin finds unclassified words. A coverage result describes static analysis only. Use `python tools/aot.py --help` for options.

The local Qilin 0.8.4 run produced the following counts. The AX result is for the executable shared by the two supplied AX files.

| Disc | Text words | Unclassified words |
| --- | ---: | ---: |
| `GMBE8P` | 273,824 | 0 |
| `GM2E8P` | 125,856 | 0 |
| `GFZE01` | 144,256 | 0 |
| `GFZJ8P` | 536,520 | 39 |

## Compile a local disc executable

`prepare` reads the DOL from your image and uses the external recompiler to generate C++. It saves the DOL, generated code, DOL hash, and lift report under `build/local-recomp/<name>`, which Git ignores. Use an RVZ/WIA-capable `qilin-disc` or DolphinTool for compressed images. A raw ISO can be read directly.

```sh
python tools/recompile.py prepare GMBE8P "../ROMs/Super Monkey Ball (USA).zip" \
  --qilin /path/to/qilin --disc-tool /path/to/qilin-disc
python tools/recompile.py build GMBE8P --runtime-include /path/to/qilin-checkout/runtime/include
python tools/recompile.py probe GMBE8P
```

`build` compiles and links the generated functions and checks that the catalog contains the DOL entry point. `probe` starts the entry in a separate process using Qilin's guest-memory and dispatch runtime. It can stop at an unsupported instruction, system service, or hardware access, and records the result in `probe.log` beside the build manifest.

On MSVC, GCC, and Clang, `build --compact` and `suite --compact` omit debug information from generated translation units to save disk space. Compact MSVC builds also disable incremental linking. The probe and runtime retain their usual debug information.

If MSVC runs out of heap space, retry the existing case with `build --jobs 1 --compact`. A suite that runs several discs on the same machine can use `--parallel 1 --jobs 1` to keep one native build active at a time.

For a retail GameCube probe, pass `--gamecube-video ntsc`, `pal`, or `mpal` to initialize the documented low-memory board, RAM, clock, and video values. The default probe starts with the DOL and zeroed guest memory. The `suite` command accepts multiple `NAME=IMAGE` inputs, runs each through preparation, compilation, and probing, and writes separate logs even when a case fails.

The local Qilin patches target commit `11a7365659674670691bacab2f652c2e18a5e235`. Apply the patches in `tools/local_recomp` to an isolated checkout in the following order.

1. `qilin-msr.patch`
2. `qilin-hid2.patch`
3. `qilin-hid0.patch`
4. `qilin-fpscr.patch`
5. `qilin-dcache.patch`
6. `qilin-l2.patch`
7. `qilin-timebase.patch`
8. `qilin-serial-control.patch`
9. `qilin-fpscr-ni.patch`
10. `qilin-checked-code.patch`
11. `qilin-exception-registers.patch`
12. `qilin-data-mmio.patch`

Configure with `-DQILIN_HOST=OFF` and build target `qilin` in Release mode. Use that executable with the same checkout's `runtime/include`. The synthetic tests in `tools/local_recomp` verify register reads, writes, privilege, and access checks. FPSCR supports masked control writes and direct set/clear of the non-IEEE mode bit. Arithmetic remains gated to the implemented mode.

Pass `--immutable-code` to `probe` or `suite` with the guarded HID0 build. It checks writes against exact DOL text ranges, including writes through the uncached MEM1 mirror. Data sharing a host page with text remains writable. This mode enables the instruction-cache control behavior for fixed translated code. It requires a fresh guarded lift and a matching runtime, and supports probes without external device or DMA writers.

Pass `--data-cache` with the D-cache patch to attach the serial L1 backend and enable the same text guard. It distinguishes cached reads and writes from direct backing-memory access, writes back dirty evictions, and implements cache block zero, writeback, flush, and invalidate. The cache starts disabled and follows the guest's HID0 requests within the modeled modes.

Pass `--l2-cache` to `suite` to select timed translation and attach the unified L2 alongside L1. With separate commands, pass `--l2-timing` to `prepare` and `--l2-cache` to `probe`. The timed build tracks L1 instruction-cache fills and advances a deterministic clock by one tick per executed guest instruction. L2 invalidation clears its busy bit after 32,768 ticks. The clock approximates hardware timing. This mode supports a serial MEM1 probe without external bus masters. [IBM Gekko manual, section 9.1.4](https://fenixfox-studios.com/manual/powerpc/IBMGekkoManual.pdf#page=308)

Pass `--checked-code` to `suite` with the fetched-word patch to allow guest stores to DOL text and verify each instruction before executing its native translation. For separate commands, use `prepare --l2-timing` and `probe --checked-code`. A valid L1 instruction sector keeps its fetched bytes until invalidation or eviction. A changed fetched word traps before its previous translation runs. At a return or guest trap, the probe reports byte changes in the 14 defined low-prefix Gekko vector slots as observed in physical MEM1 backing. Vector bodies copied outside translated DOL text still require native dispatch. [IBM Gekko exception table](https://fenixfox-studios.com/manual/powerpc/IBMGekkoManual.pdf#page=159)

Pass `--processor-interface` to `probe` or `suite` with the MMIO patch to add the two Flipper PI interrupt registers at `0xCC003000` and `0xCC003004`. This option attaches the serial data cache. The probe starts with device interrupt lines inactive and the reset switch released. It accepts the modeled aligned 32-bit PI accesses. Other registers, DMA and delivery of CPU interrupts still require models. [Linux Flipper PI driver](https://github.com/torvalds/linux/blob/v6.12/arch/powerpc/platforms/embedded6xx/flipper-pic.c)

Pass `--memory-interface` to add the 16-bit MI interrupt mask at `0xCC00401C`. The mask starts clear and retains the five documented enable bits. Protection regions, MI faults, and their delivery still require models. [libogc Memory Interface interrupt setup](https://github.com/devkitPro/libogc/blob/v2.8.0/libogc/irq.c#L249-L262)

Pass `--dsp-control` to add the 16-bit DSP control register at `0xCC00500A` in an explicitly halted profile. It supports interrupt enables and acknowledgment. Requests to reset or start the DSP, transfer its bootstrap, or run DMA still require DSP and DMA models. [GameCube DSP User's Manual](https://github.com/dolphin-emu/dolphin/blob/master/docs/DSP/GameCube_DSP_Users_Manual/GameCube_DSP_Users_Manual.tex#L391-L403)

Pass `--audio-control` to add the 32-bit Audio Interface control at `0xCC006C00` for a stopped stream. The probe exposes the configured 48 kHz stream and 32 kHz DMA rates and accepts interrupt enable and acknowledgment writes. Playback, rate changes, and counter resets still require an audio engine. [GameCube Audio Interface registers](https://hitmen.c02.at/files/yagcd/yagcd/chap5.html#sec5.10)

Pass `--exi-control` to add the EXI parameter and read-only transfer-control registers for the three idle channels. The probe supports interrupt enables and acknowledgment. Channel 0 keeps ROM disabled. Device selection and starting transfers require EXI backends. [GameCube External Interface registers](https://hitmen.c02.at/files/yagcd/yagcd/chap5.html#sec5.9)

Pass `--empty-serial-port` for an explicitly unpopulated Serial Port 1 profile. Its immediate transfers use the selected EXI bit clock, latch transfer completion and update the PI EXI interrupt line when enabled. Empty reads return zero to match Dolphin's no-device profile. Other external ports, built-in devices and DMA remain outside this profile. This option attaches EXI, PI and the timed cache path. With separate commands, use a translation made with `prepare --l2-timing`. [GameCube External Interface registers](https://hitmen.c02.at/files/yagcd/yagcd/chap5.html#sec5.9) [Dolphin no-device implementation](https://github.com/dolphin-emu/dolphin/blob/master/Source/Core/Core/HW/EXI/EXI_Device.cpp#L39-L49)

Pass `--video-clock 27` or `--video-clock 54` to select the nominal value of the read-only VI clock register exposed by the probe. Beam position, video interrupts and scanout still require a video backend. [GameCube Video Interface registers](https://hitmen.c02.at/files/yagcd/yagcd/chap5.html#sec5.3)

Pass `--serial-poll` to add the three 32-bit SI registers at `0xCC006430`, `0xCC006434`, and `0xCC006438`, plus the 128-byte command buffer at `0xCC006480`. The probe retains polling timing fields with automatic polls disabled and supports acknowledging transfer completion and channel errors. [GameCube Serial Interface registers](https://hitmen.c02.at/files/yagcd/yagcd/chap5.html#sec5.8)

Pass `--disconnected-controllers` to use timed command transfers on four empty controller ports. This option attaches SI, PI and the timed cache path. A transfer keeps its command buffer, completes with a no-response error and updates the PI serial interrupt line when enabled. The delay approximates the command wire time plus a 65 µs response window. CPU interrupt delivery and connected controllers still require backends. With separate commands, build from a translation made with `prepare --l2-timing`. [GameCube Serial Interface registers](https://hitmen.c02.at/files/yagcd/yagcd/chap5.html#sec5.8)

The timed probe starts with instruction and data address translation enabled for its fixed MEM1 aliases. Guest code can still switch the supported floating-point enable state. A request to switch address-translation modes traps. [GameCube boot register and BAT setup](https://github.com/dolphin-emu/dolphin/blob/master/Source/Core/Core/Boot/Boot_BS2Emu.cpp#L67-L116)

The time-base patch advances the 64-bit register once per 12 modeled ticks. It supports upper and lower reads, wraparound, and supervisor-only half writes. The clock runs with the timed probe's guest instructions, using the Gekko core-to-time-base ratio. [IBM Gekko manual, section 2.3.5.1](https://datasheets.chipdb.org/IBM/PowerPC/Gekko/gekko_user_manual.pdf#page=120)

The serial-control patch records HID0's speculative-access setting in the serial backend and supports a quiescent performance monitor. Supervisor code can read the controls and set the four counter values while event counting and overflow interrupts remain disabled. Active monitoring modes trap. [IBM Gekko manual, chapter 11](https://fenixfox-studios.com/manual/powerpc/IBMGekkoManual.pdf#page=330)

The exception-register patch supports supervisor reads and writes of SPRG0–3 and SRR0–1. Hardware exception entry and `rfi` still require native dispatch.

All four supplied executables compiled and linked on Windows. The timed probes now pass L2 initialization. Super Monkey Ball 2, F-Zero GX, and F-Zero AX also pass the subsequent time-base and serial control operations.

Checked-code probes of all four supplied DOLs passed the SDK's writes to its exception template. The probes observed backing-memory changes in all 14 architected low-prefix vector slots and reached the PI interrupt mask at `0xCC003004`. The table records successful fetch and dispatch progress of the original DOLs with PI disabled. [IBM Gekko exception table](https://fenixfox-studios.com/manual/powerpc/IBMGekkoManual.pdf#page=159)

| Supplied disc | Checked-code case | Lifted functions | Stub functions | Modeled guest instructions at PI trap |
| --- | --- | ---: | ---: | ---: |
| `GMBE8P` | `GMBE8P-checked` | 3,347 | 86 | 376,829 |
| `GM2E8P` | `GM2E8P-checked` | 2,025 | 78 | 152,837 |
| `GFZE01` | `GFZE01-checked` | 2,220 | 84 | 141,342 |
| `GFZJ8P` | `GFZJ8P-checked` | 5,230 | 97 | 382,480 |

The newer probes passed the PI, MI, halted DSP, stopped audio, and idle EXI interrupt controls. Each stopped when startup reached a device operation outside the probe's supported profiles.

| Supplied disc | Latest case | Lifted functions | Stub functions | First unsupported device operation |
| --- | --- | ---: | ---: | --- |
| `GMBE8P` | `GMBE8P-pi` | 3,348 | 85 | EXI channel 0 device-select write at `0xCC006800` |
| `GM2E8P` | `GM2E8P-pi` | 2,026 | 77 | EXI channel 0 device-select write at `0xCC006800` |
| `GFZE01` | `GFZE01-pi` | 2,221 | 83 | DI configuration read at `0xCC006024` with the empty Serial Port 1 profile |
| `GFZJ8P` | `GFZJ8P-pi` | 5,231 | 96 | DI configuration read at `0xCC006024` with the empty Serial Port 1 profile |
