# AV-Flipper QilinRecomp

This checkout contains development tools for inspecting local GameCube and Triforce images, testing ahead-of-time PowerPC code generation in C++23, and checking a Vulkan 1.3 device. It has no playable game builds. The repository contains original tooling and synthetic test inputs. Disc images and temporary executables stay local.

## Target images

| Title | Platform | Requested release |
| --- | --- | --- |
| Super Monkey Ball | GameCube | USA, `GMBE8P` |
| Super Monkey Ball 2 | GameCube | USA, `GM2E8P` |
| F-Zero GX | GameCube | USA, `GFZE01` |
| F-Zero AX | Triforce | `GDT-0004` / `GDT-0006`, Rev C/D/E |

## Inspect your local images

Run from the repository root with Python 3.11 or later. The example uses the sibling `ROMs` directory next to this checkout.

```powershell
py -3 tools/media.py ../ROMs
py -3 tools/media.py ../ROMs --json
```

A matching disc header identifies the disc family. For compressed images, the inventory checks metadata. Triforce arcade revision letters require independent evidence.

Add `--validate-filesystem` to check raw disc filesystem bounds, name offsets and directory nesting. To check RVZ or WIA in the same run, supply an RVZ/WIA-capable `qilin-disc` executable. The command exits with a failure status if any requested validation cannot complete.

```sh
python tools/media.py ../ROMs --validate-filesystem --disc-tool /path/to/qilin-disc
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

## Check ahead-of-time code generation

The smoke test uses an external Qilin recompiler and its matching `runtime/include` directory from an existing local checkout. It generates two original PowerPC DOLs, lifts them to C++, compiles them with a GCC- or Clang-compatible C++23 driver, and checks their numeric results. The fixtures cover arithmetic and wraparound, signed branches, a loop, and a direct function call that preserves the link register. All generated files live in a temporary directory.

```sh
python tools/aot.py --qilin /path/to/qilin smoke \
  --runtime-include /path/to/qilin-checkout/runtime/include --cxx clang++
```

To classify words in the executable's text sections, use `coverage`. For RVZ or WIA, supply the external `qilin-disc` reader. ZIP members that require that reader are copied to a temporary directory, so allow disk space for the unzipped RVZ or WIA.

```sh
python tools/aot.py --qilin /path/to/qilin coverage \
  --disc-tool /path/to/qilin-disc "../ROMs/Super Monkey Ball (USA).zip"
```

Coverage exits with code 3 when Qilin finds unclassified words. A coverage result describes static analysis only. Use `python tools/aot.py --help` for options.

The local Qilin 0.8.4 run produced the following counts. The AX result is for the executable shared by the two supplied AX files.

| Disc | Text words | Unclassified words |
| --- | ---: | ---: |
| `GMBE8P` | 273,824 | 0 |
| `GM2E8P` | 125,856 | 0 |
| `GFZE01` | 144,256 | 0 |
| `GFZJ8P` | 536,520 | 39 |
