# The games' shared runtime (native OS, threads, devices, GX renderer), seeded from the other
# Qilin GameCube recomps, and each game's program (avf_game_program).
# Included from the top-level CMakeLists.txt after the Vulkan block (qilin_volk).

include(FetchContent)
set(FETCHCONTENT_QUIET ON)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
set(SDL_X11_XTEST OFF CACHE BOOL "" FORCE)
if(QILIN_IOS)
    # Not used on iPadOS: OpenGL ES (the renderer is Vulkan's, through MoltenVK),
    # the camera, and HIDAPI, whose Bluetooth controllers would need a Bluetooth
    # permission; controllers come through Apple's GameController framework.
    set(SDL_OPENGLES OFF CACHE BOOL "" FORCE)
    set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
    set(SDL_HIDAPI OFF CACHE BOOL "" FORCE)
elseif(ANDROID)
    # The game draws with Vulkan. SDL's OpenGL ES renderer would need
    # libGLESv2 and libEGL in the link the phone makes of the game
    # (DeviceBuild.java), which the APK's kit doesn't carry.
    set(SDL_OPENGLES OFF CACHE BOOL "" FORCE)
endif()
FetchContent_Declare(SDL3 GIT_REPOSITORY https://github.com/libsdl-org/SDL GIT_TAG release-3.4.20 GIT_SHALLOW ON)
# Dear ImGui (MIT) for the settings menu, pinned as in the other Qilin recomps.
qilin_declare_archive(imgui https://github.com/ocornut/imgui/archive/c1aaac65e896a45f81f47a4d68f9959e0f86c859.tar.gz
    b3d8f99838bb3ff05e14185562345f85e00c032da4d8fc277608d7898d847114)
FetchContent_MakeAvailable(SDL3 imgui)
# SDL's Wayland protocol headers, made from its own XML, before the system's: SDL adds
# them as a system folder, and zig's compiler (the Linux download's) searches the system's
# /usr/include first, whose older wayland-client-protocol.h lacks what SDL uses
# (WL_KEYBOARD_KEY_STATE_REPEATED). SDL includes them in quotes, and -iquote folders come
# before every -I and -isystem one (as Toy Commander QilinRecomp does).
if(TARGET SDL3-static AND EXISTS "${sdl3_BINARY_DIR}/wayland-generated-protocols" AND NOT MSVC)
    target_compile_options(SDL3-static BEFORE PRIVATE "-iquote${sdl3_BINARY_DIR}/wayland-generated-protocols")
endif()
add_library(qilin_imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp)
target_include_directories(qilin_imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_compile_definitions(qilin_imgui PUBLIC IMGUI_IMPL_VULKAN_NO_PROTOTYPES VK_NO_PROTOTYPES IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
target_link_libraries(qilin_imgui PUBLIC SDL3::SDL3-static Vulkan::Headers)
target_compile_options(qilin_imgui PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/W0,-w>)
# The downloads' launcher, `Play AV-Flipper` (tools/player-kit/launcher/launcher.cmake).
# (Not on Android: the app's own LauncherActivity, tools/player-kit/android.)
if(NOT ANDROID)
    qilin_launcher_program(IMGUI_DIR ${imgui_SOURCE_DIR} LIBRARIES qilin_imgui qilin_volk SDL3::SDL3-static Threads::Threads)
endif()
# SMAA's tables and AMD FSR 1's constants (both MIT), pinned in host/shaders/post/third_party.txt.
set(QILIN_POST_SOURCES ${CMAKE_BINARY_DIR}/_deps/qilin_post)
qilin_fetch_pinned_sources(${CMAKE_CURRENT_SOURCE_DIR}/host/shaders/post/third_party.txt ${QILIN_POST_SOURCES})

add_library(qilin_host STATIC host/src/vulkan.cpp host/src/display.cpp host/src/post.cpp host/src/fsr_constants.cpp
            host/src/capture.cpp host/src/audio.cpp host/src/thread_priority_desktop.cpp host/src/wasapi.cpp host/src/paths.cpp host/src/image.cpp host/src/png_read.cpp host/src/png_write.cpp
            host/src/session_end.cpp)
target_include_directories(qilin_host PUBLIC host/include PRIVATE ${QILIN_POST_SOURCES} runtime/include)  # (qilin/path.hpp)
target_include_directories(qilin_host PRIVATE runtime/include)  # (qilin/rt/thread.hpp, which needs nothing linked)
target_link_libraries(qilin_host PUBLIC qilin_volk PRIVATE SDL3::SDL3-static qilin_warnings)
if(WIN32)  # (WASAPI's exclusive mode: COM, wasapi.cpp)
    target_link_libraries(qilin_host PRIVATE ole32)
endif()
if(QILIN_IOS)  # iPadOS and iOS: the app's side (host/include/qilin/host/ios.hpp), MoltenVK linked in
    target_sources(qilin_host PRIVATE host/src/ios.cpp host/src/moltenvk.cpp)
endif()
if(NOT MSVC)
    set_source_files_properties(host/src/vulkan.cpp host/src/display.cpp host/src/post.cpp host/src/audio.cpp host/src/paths.cpp
                                host/src/ios.cpp host/tests/vktest.cpp PROPERTIES COMPILE_OPTIONS -Wno-missing-field-initializers)
endif()
set_source_files_properties(host/src/fsr_constants.cpp PROPERTIES COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/W0,-w>")

set(avf_src ${CMAKE_CURRENT_SOURCE_DIR}/flipper/src)

# The console's ROM font, which the game draws its memory card messages with (OSFont is lifted):
# Dolphin's replacement Western and Japanese fonts, made from Droid Sans (Apache-2.0),
# fetched pinned and built into the game as bytes (os.cpp's __OSReadROM serves them).
set(ipl_font_commit 0f1ce0e1f42ae6f149405778457116abba87af72)
set(ipl_font_dir ${CMAKE_BINARY_DIR}/_deps/ipl_font)
qilin_fetch_file(https://raw.githubusercontent.com/dolphin-emu/dolphin/${ipl_font_commit}/Data/Sys/GC/font_western.bin
               ${ipl_font_dir}/font_western.bin 4ad991be2b0aa305f09b90a79fc50f57833b30b008890b5ef1336cc3d9d0bae0)
qilin_fetch_file(https://raw.githubusercontent.com/dolphin-emu/dolphin/${ipl_font_commit}/Data/Sys/GC/font-licenses.txt
               ${ipl_font_dir}/font-licenses.txt 5cf813ce581cbd1e8dc7d024f7190754842900d66300488bca6f1531fc1be86e)
qilin_fetch_file(https://raw.githubusercontent.com/dolphin-emu/dolphin/${ipl_font_commit}/Data/Sys/GC/font_japanese.bin
               ${ipl_font_dir}/font_japanese.bin 38f9f59d505bc4e2d86b0196706195f33ad72b7fe9d029cf263072cde19d044f)
file(READ ${ipl_font_dir}/font_japanese.bin ipl_japanese_hex HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1,\n" ipl_japanese_bytes "${ipl_japanese_hex}")
file(READ ${ipl_font_dir}/font_western.bin ipl_font_hex HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," ipl_font_bytes "${ipl_font_hex}")
file(WRITE ${ipl_font_dir}/ipl_font.cpp.in
     "// Generated by flipper.cmake from Dolphin's Western and Japanese fonts (Apache-2.0: font-licenses.txt beside it).\n"
     "#include <cstddef>\n#include <cstdint>\nnamespace avf {\n"
     "extern const uint8_t kWesternFont[] = {${ipl_font_bytes}};\n"
     "extern const size_t kWesternFontSize = sizeof(kWesternFont);\n"
     "extern const uint8_t kJapaneseFont[] = {\n${ipl_japanese_bytes}};\n"
     "extern const size_t kJapaneseFontSize = sizeof(kJapaneseFont);\n}\n")
configure_file(${ipl_font_dir}/ipl_font.cpp.in ${ipl_font_dir}/ipl_font.cpp COPYONLY)
set(avf_runtime_sources
    save_history.cpp latency.cpp main.cpp boot.cpp os.cpp dvd.cpp vi.cpp threads.cpp gpu.cpp video.cpp pad.cpp
    card.cpp exi.cpp ar.cpp later.cpp hw.cpp dsp.cpp recorder.cpp texture.cpp pack_names.cpp renderer.cpp
    interp.cpp mtxtag.cpp settings.cpp restart.cpp profile.cpp menu.cpp priority.cpp dsp_trace.cpp input.cpp
    enhance.cpp hud.cpp rel_module.cpp music_ring.cpp)
# AMD FSR 3 (FidelityFX SDK v2.4.0, MIT; third_party/fsr3): the renderer's upscaler, frame generation and motion vectors.
set(avf_fsr3_sources fsr3/fsr3_upscale.cpp fsr3/fsr3_fg.cpp fsr3/fsr3_inputs.cpp)
list(TRANSFORM avf_fsr3_sources PREPEND ${avf_src}/)
# F-Zero AX's arcade hardware (a Triforce game's only: main.cpp).
set(avf_triforce_sources baseboard.cpp jvs.cpp wheel.cpp card_reader.cpp host_ram.cpp triforce.cpp)
list(TRANSFORM avf_triforce_sources PREPEND ${avf_src}/triforce/)
list(TRANSFORM avf_runtime_sources PREPEND ${avf_src}/)
list(APPEND avf_runtime_sources ${CMAKE_CURRENT_SOURCE_DIR}/host/src/thread_priority.cpp)
list(APPEND avf_runtime_sources ${avf_triforce_sources})
list(APPEND avf_runtime_sources ${avf_fsr3_sources})
list(APPEND avf_runtime_sources ${CMAKE_CURRENT_SOURCE_DIR}/host/src/dsp_core.cpp ${CMAKE_CURRENT_SOURCE_DIR}/host/src/dsp_ax.cpp ${ipl_font_dir}/ipl_font.cpp)
list(APPEND avf_runtime_sources ${CMAKE_CURRENT_SOURCE_DIR}/recomp/src/rel.cpp)  # (linking the disc's modules again: rel_module.cpp)
# Every game's description is in every program; avf_game_<exe>, one small library each, says which
# the program is (games/game.hpp).
foreach(game IN LISTS AVF_GAMES)
    list(APPEND avf_runtime_sources ${CMAKE_CURRENT_SOURCE_DIR}/flipper/games/${game}.cpp)
    add_library(avf_game_${game} STATIC ${CMAKE_CURRENT_SOURCE_DIR}/flipper/games/select.cpp)
    target_include_directories(avf_game_${game} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/runtime/include)
    target_compile_definitions(avf_game_${game} PRIVATE AVF_GAME=${game})
    target_link_libraries(avf_game_${game} PRIVATE qilin_warnings)
endforeach()
if(ANDROID)  # the touch controller (android_touch.hpp)
    list(APPEND avf_runtime_sources ${avf_src}/android_touch.cpp)
endif()

function(avf_manifest target)
    if(MSVC)
        target_sources(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/flipper/res/flipper.manifest)
    elseif(WIN32)
        target_sources(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/flipper/res/flipper.rc)
    endif()
endfunction()

# What everything compiled against the runtime needs: its headers, its libraries.
function(avf_game_target target)
    target_include_directories(${target} PRIVATE ${avf_src} ${CMAKE_CURRENT_SOURCE_DIR}/host/src ${CMAKE_CURRENT_SOURCE_DIR}/recomp/src)
    target_link_libraries(${target} PRIVATE qilin_rt qilin_dol qilin_disc qilin_host qilin_imgui SDL3::SDL3-static)
    target_compile_definitions(${target} PRIVATE AVF_VERSION="${PROJECT_VERSION}")
    # The lifted code's floating point is the guest's, operation by operation: never fused
    # (GCC and Clang contract a*b+c into an FMA by default; MSVC's /fp:precise doesn't).
    if(NOT MSVC)
        target_compile_options(${target} PRIVATE -ffp-contract=off)
    endif()
    if(MSVC)
        # Bounded: a lifted file's compiler takes up to about 1 GB.
        target_compile_options(${target} PRIVATE /MP6 /utf-8)
    endif()
endfunction()

# avf_program(<target> <exe>): the runtime, compiled once for every program (avf_runtime), as the
# game <exe>; its lifted code, or stand-ins for it, are the target's own sources.
function(avf_program target exe)
    avf_manifest(${target})
    avf_game_target(${target})
    target_link_libraries(${target} PRIVATE avf_runtime avf_game_${exe})
    if(WIN32)
        target_link_libraries(${target} PRIVATE winmm)
    endif()
    if(MSVC)
        target_link_options(${target} PRIVATE /STACK:16777216)
    elseif(WIN32)
        target_link_options(${target} PRIVATE -Wl,--stack,16777216)  # (MinGW: the same 16 MB main stack)
    endif()
endfunction()

if(QILIN_PLAYER_KIT)
    include(tools/player-kit/kit.cmake)  # the downloads' prebuilt runtime (avf_kit)
endif()
# avf_game_program(<exe>): a game whose disc is given (CMakeLists.txt's avf_game). The OS, DVD, VI,
# PAD, CARD, SI and EXI libraries in its code are replaced by flipper/src, as its plan says.
function(avf_game_program exe)
    set(dir "${CMAKE_CURRENT_BINARY_DIR}/games/${exe}")
    set(lifted ${AVF_${exe}_SOURCES} "${dir}/dsp_ucode.cpp")
    add_executable(${exe} ${lifted})
    add_dependencies(${exe} ${exe}_lift)
    avf_program(${exe} ${exe})
    target_include_directories(${exe} PRIVATE "${dir}/game")
    if(QILIN_SANITIZE AND NOT QILIN_SANITIZE_LIFTED)  # (CMakeLists.txt: the lifted code without them)
        set_source_files_properties(${lifted} PROPERTIES COMPILE_OPTIONS "-w;-fno-sanitize=all;-g0")
    else()
        set_source_files_properties(${lifted} PROPERTIES COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/w;/bigobj,-w>")
    endif()
    # One captured AX frame mixed again without the game: the DSP's host time and output (tests/dsp_bench.cpp).
    add_executable(${exe}_dsp_bench EXCLUDE_FROM_ALL flipper/tests/dsp_bench.cpp host/src/dsp_core.cpp host/src/dsp_ax.cpp "${dir}/dsp_ucode.cpp")
    target_include_directories(${exe}_dsp_bench PRIVATE ${avf_src} host/src)
    target_link_libraries(${exe}_dsp_bench PRIVATE qilin_warnings)
    if(MSVC)  # (symbols for its --profile)
        target_compile_options(${exe}_dsp_bench PRIVATE /Zi)
        target_link_options(${exe}_dsp_bench PRIVATE /DEBUG /OPT:REF /OPT:ICF)
        target_link_libraries(${exe}_dsp_bench PRIVATE dbghelp)
    endif()
endfunction()

if(AVF_DISC_GAMES AND (QILIN_IOS OR ANDROID))
    message(FATAL_ERROR "iOS and Android builds make their kits only (QILIN_PLAYER_KIT=ON): the games are built from the player's disc by the app or its Xcode project")
elseif(NOT QILIN_IOS AND NOT ANDROID AND NOT QILIN_PLAYER_KIT)  # (the kits compile the runtime themselves)
    add_library(avf_runtime OBJECT ${avf_runtime_sources})
    avf_game_target(avf_runtime)
    target_link_libraries(avf_runtime PRIVATE qilin_warnings)
    foreach(game IN LISTS AVF_DISC_GAMES)
        avf_game_program(${game})
    endforeach()
    # Each program compiled and linked without game data: stand-ins for its lifted code.
    foreach(game IN LISTS AVF_GAMES)
        add_executable(${game}_runtime_check tools/player-kit/link_check.cpp ${avf_src}/dsp_no_ucode.cpp)
        avf_program(${game}_runtime_check ${game})
        target_link_libraries(${game}_runtime_check PRIVATE qilin_warnings)
        if(BUILD_TESTING)
            # It says which game and version it is.
            add_test(NAME ${game}_version_test COMMAND ${game}_runtime_check --version)
            string(REGEX REPLACE " \\([^)]*\\)$" "" game_title "${AVF_${game}_BUILD}")
            set_tests_properties(${game}_version_test PROPERTIES TIMEOUT 60
                PASS_REGULAR_EXPRESSION "AV-Flipper QilinRecomp ${PROJECT_VERSION}: ${game_title} \\(")
        endif()
    endforeach()
endif()
if(NOT MSVC)
    set_source_files_properties(${avf_src}/renderer.cpp ${avf_src}/menu.cpp PROPERTIES COMPILE_OPTIONS -Wno-missing-field-initializers)
endif()

if(BUILD_TESTING)
    # The sound output on SDL's dummy driver (never heard): its queue, the latency setting, running dry.
    add_executable(qilin_audio_test host/tests/audio_callback_test.cpp)
    add_executable(qilin_audio_recovery_test host/tests/audio_recovery_test.cpp)
    target_include_directories(qilin_audio_recovery_test PRIVATE runtime/include)
    target_link_libraries(qilin_audio_recovery_test PRIVATE qilin_host SDL3::SDL3-static qilin_warnings)
    add_test(NAME qilin_audio_recovery_test COMMAND qilin_audio_recovery_test)
    set_tests_properties(qilin_audio_recovery_test PROPERTIES TIMEOUT 60)
    target_link_libraries(qilin_audio_test PRIVATE qilin_host SDL3::SDL3-static qilin_warnings)
    add_test(NAME qilin_audio_test COMMAND qilin_audio_test)
    set_tests_properties(qilin_audio_test PROPERTIES TIMEOUT 120 ENVIRONMENT SDL_AUDIO_DRIVER=dummy)
    # The sound on a device of 16 kHz: audio.cpp built once more, told so by the test (never heard).
    add_executable(qilin_low_rate_device_test host/tests/low_rate_device_test.cpp host/src/audio.cpp)
    target_compile_definitions(qilin_low_rate_device_test PRIVATE SDL_GetAudioDeviceFormat=low_rate_device_format)
    target_include_directories(qilin_low_rate_device_test PRIVATE runtime/include)
    target_link_libraries(qilin_low_rate_device_test PRIVATE qilin_host SDL3::SDL3-static qilin_warnings)
    add_test(NAME qilin_low_rate_device_test COMMAND qilin_low_rate_device_test)
    set_tests_properties(qilin_low_rate_device_test PROPERTIES TIMEOUT 60)
    # The bridge over a gap's edges and the silence fed through one (audio.hpp's AudioTransitions); no device.
    add_executable(qilin_card_choice_test host/tests/card_choice_test.cpp)
    target_include_directories(qilin_card_choice_test PRIVATE host/include)
    target_link_libraries(qilin_card_choice_test PRIVATE qilin_warnings)
    add_test(NAME qilin_card_choice_test COMMAND qilin_card_choice_test)

    add_executable(qilin_audio_transition_test host/tests/audio_transition_test.cpp)
    target_include_directories(qilin_audio_transition_test PRIVATE host/include)
    target_link_libraries(qilin_audio_transition_test PRIVATE qilin_warnings)
    add_test(NAME qilin_audio_transition_test COMMAND qilin_audio_transition_test)
    add_executable(qilin_audio_band_limit_test host/tests/audio_band_limit_test.cpp)
    target_include_directories(qilin_audio_band_limit_test PRIVATE host/include)
    target_link_libraries(qilin_audio_band_limit_test PRIVATE qilin_warnings)
    add_test(NAME qilin_audio_band_limit_test COMMAND qilin_audio_band_limit_test)
    # The data folder from AVF_SAVE_DIR named in Japanese and with accents, with no UTF-8
    # manifest: created where it says, a file written and read back there.
    add_executable(qilin_paths_test host/tests/paths_test.cpp)
    target_link_libraries(qilin_paths_test PRIVATE qilin_host qilin_rt qilin_warnings)
    add_test(NAME qilin_paths_test COMMAND qilin_paths_test)
    if(WIN32)
        add_test(NAME qilin_paths_profile_test COMMAND qilin_paths_test --profile)
    endif()
    add_executable(flipper_render_test flipper/tests/render_test.cpp ${avf_src}/recorder.cpp ${avf_src}/latency.cpp
                   ${avf_src}/texture.cpp ${avf_src}/pack_names.cpp ${avf_src}/renderer.cpp ${avf_src}/priority.cpp host/src/thread_priority.cpp ${avf_src}/gpu.cpp
                   ${avf_src}/interp.cpp ${avf_src}/mtxtag.cpp ${avf_src}/hud.cpp ${avf_fsr3_sources})
    target_include_directories(flipper_render_test PRIVATE ${avf_src})
    target_link_libraries(flipper_render_test PRIVATE qilin_dol qilin_host qilin_rt qilin_warnings)
    add_test(NAME flipper_render_test COMMAND flipper_render_test)
    set_tests_properties(flipper_render_test PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1500)
    # A benchmark's count of 0 (or "-1", or a word) is refused by name before anything is read (it was an
    # empty set of times: a median of nothing, a division by zero). Skipped, as the rest, without Vulkan 1.3.
    add_test(NAME flipper_render_test_counts COMMAND flipper_render_test --bench-pipe no-such-capture.dff 0)
    set_tests_properties(flipper_render_test_counts PROPERTIES TIMEOUT 60
        PASS_REGULAR_EXPRESSION "--bench-pipe: \"0\" isn't a count" SKIP_REGULAR_EXPRESSION "skipped")
    set(avf_drawing_tests qilin_vktest qilin_padtest flipper_render_test flipper_scaled_copy_test)
    # The same with every renderer multisampled 4x (the menu's setting), as players may have it. Not
    # under the sanitizers: with ASan's leak check, lavapipe compiling every pipeline again took it
    # past 25 minutes in CI's job, and the render test's own multisampling checks run there still.
    if(NOT QILIN_SANITIZE)
        add_test(NAME flipper_render_test_msaa COMMAND flipper_render_test)
        set_tests_properties(flipper_render_test_msaa PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1500 ENVIRONMENT "AVF_MSAA=4")
        list(APPEND avf_drawing_tests flipper_render_test_msaa)
        # What reads the depth and the constant alpha, as on a GPU without dual-source blending (many
        # phones): the depth has a stencil beside it there.
        add_test(NAME flipper_no_dual_source_test COMMAND flipper_render_test --no-dual-source-test)
        set_tests_properties(flipper_no_dual_source_test PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600 ENVIRONMENT "AVF_MSAA=4")
        # And where the depth can't be resolved without the stencil.
        add_test(NAME flipper_stencil_resolve_test COMMAND flipper_render_test --no-dual-source-test)
        set_tests_properties(flipper_stencil_resolve_test PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600 ENVIRONMENT "AVF_MSAA=4;AVF_STENCIL_RESOLVE=1")
        list(APPEND avf_drawing_tests flipper_no_dual_source_test flipper_stencil_resolve_test)
    endif()
    # And with every optional feature of the device off (Gpu::create), as on the plainest phone: a pipeline
    # a blend state, logic ops blended, no dual-source blending. Not under the sanitizers, as above.
    if(NOT QILIN_SANITIZE)
        add_test(NAME flipper_render_test_plain COMMAND flipper_render_test)
        set_tests_properties(flipper_render_test_plain PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1500 ENVIRONMENT "QILIN_PLAIN_GPU=1")
        list(APPEND avf_drawing_tests flipper_render_test_plain)
    endif()
    # Blend states new to a run on such a device, their pipelines built beside the drawing.
    add_test(NAME flipper_blend_states_test COMMAND flipper_render_test --blend-states-test)
    set_tests_properties(flipper_blend_states_test PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1500)  # (GCC with ASan: 300 s)
    list(APPEND avf_drawing_tests flipper_blend_states_test)
    add_test(NAME flipper_scaled_copy_test COMMAND flipper_render_test --scaled-copy-test)  # (the deflicker filter at 2x)
    set_tests_properties(flipper_scaled_copy_test PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1500)
    add_test(NAME flipper_no_threads_test COMMAND flipper_render_test --no-threads-test)  # (the renderer refused its threads)
    set_tests_properties(flipper_no_threads_test PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1500)
    list(APPEND avf_drawing_tests flipper_no_threads_test)
    add_test(NAME flipper_mtxtag_test COMMAND flipper_render_test --mtxtag-check)  # (the tagging loader writes the original's bytes)
    add_test(NAME flipper_watch_test COMMAND flipper_render_test --watch-test)  # (the texture cache's page watch; no GPU)
    add_test(NAME flipper_pack_test COMMAND flipper_render_test --pack-test)  # (texture packs: names, PNG files, dumps, replacements; no GPU)
    set_tests_properties(flipper_pack_test PROPERTIES TIMEOUT 60)
    add_test(NAME flipper_copy_marks_test COMMAND flipper_render_test --copy-marks-test)  # (what an EFB copy leaves in memory; no GPU)
    add_test(NAME flipper_copy_marks_unwatched_test COMMAND flipper_render_test --copy-marks-test)
    set_tests_properties(flipper_copy_marks_test flipper_copy_marks_unwatched_test PROPERTIES TIMEOUT 60)
    set_tests_properties(flipper_copy_marks_unwatched_test PROPERTIES ENVIRONMENT "AVF_TEXTURE_WATCH=0")
    set_tests_properties(flipper_watch_test PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    set_tests_properties(flipper_mtxtag_test PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    # The command decoder and the vertex decoders, each layout checked (no GPU); then the compiled
    # decoders against the per-vertex one, and everything in the full layout.
    add_test(NAME flipper_decode_test COMMAND flipper_render_test --decode-test)
    add_test(NAME flipper_decode_check_test COMMAND flipper_render_test --decode-test)
    add_test(NAME flipper_decode_full_test COMMAND flipper_render_test --decode-test)
    set_tests_properties(flipper_decode_test flipper_decode_check_test flipper_decode_full_test PROPERTIES TIMEOUT 60)
    set_tests_properties(flipper_decode_check_test PROPERTIES ENVIRONMENT AVF_CHECK_DECODE=1)
    set_tests_properties(flipper_decode_full_test PROPERTIES ENVIRONMENT AVF_FULL_VERTICES=1)
    # The pixel engine's token and draw-done interrupts, one per acknowledgement (no GPU needed).
    add_test(NAME flipper_pe_test COMMAND flipper_render_test --pe)
    set_tests_properties(flipper_pe_test PROPERTIES TIMEOUT 60)
    # The command FIFOs swapped as Super Monkey Ball and F-Zero GX swap them, with the GPU's own thread and without.
    add_test(NAME flipper_fifo_test COMMAND flipper_render_test --fifo)
    add_test(NAME flipper_fifo_one_thread_test COMMAND flipper_render_test --fifo)
    set_tests_properties(flipper_fifo_test flipper_fifo_one_thread_test PROPERTIES TIMEOUT 60)
    set_tests_properties(flipper_fifo_one_thread_test PROPERTIES ENVIRONMENT AVF_GPU_THREAD=0)
    # The write-gather pipe: single stores and lifted code's runs of them, round the FIFO's end, with the GPU's own thread and without.
    add_test(NAME flipper_pipe_test COMMAND flipper_render_test --pipe)
    add_test(NAME flipper_pipe_one_thread_test COMMAND flipper_render_test --pipe)
    set_tests_properties(flipper_pipe_test flipper_pipe_one_thread_test PROPERTIES TIMEOUT 60)
    set_tests_properties(flipper_pipe_one_thread_test PROPERTIES ENVIRONMENT AVF_GPU_THREAD=0)
    if(NOT MSVC)  # (Vulkan structures written {sType}, the rest zeroed, as the renderer's)
        set_source_files_properties(flipper/tests/render_test.cpp PROPERTIES COMPILE_OPTIONS -Wno-missing-field-initializers)
    endif()
    # The display's own test: a device, an offscreen picture (letterboxed, whole multiples, the CRT,
    # SMAA, FSR, a capture), read back. Skips (exit 77) where there's no Vulkan 1.3 device.
    add_executable(qilin_vktest host/tests/vktest.cpp)
    target_include_directories(qilin_vktest PRIVATE runtime/include)  # (qilin/rt/file.hpp, by controller_history.hpp)
    target_link_libraries(qilin_vktest PRIVATE qilin_host SDL3::SDL3-static qilin_warnings)
    add_test(NAME qilin_vktest COMMAND qilin_vktest)
    set_tests_properties(qilin_vktest PROPERTIES SKIP_RETURN_CODE 77)
    # A controller reaches the game (SDL's virtual gamepad), at its player's place, quick taps too.
    # Headless (SDL's offscreen driver) unless QILIN_WINDOW_TESTS or QILIN_REQUIRE_GRAPHICS asks for a window.
    add_executable(qilin_padtest host/tests/padtest.cpp)
    target_link_libraries(qilin_padtest PRIVATE qilin_host SDL3::SDL3-static qilin_warnings)
    add_test(NAME qilin_padtest COMMAND qilin_padtest)
    set_tests_properties(qilin_padtest PROPERTIES SKIP_RETURN_CODE 77)
    # Motion sensors, wheels and pedals through SDL's virtual devices, without a window.
    add_executable(qilin_devices_test host/tests/devices_test.cpp)
    target_include_directories(qilin_devices_test PRIVATE host/src)
    target_link_libraries(qilin_devices_test PRIVATE qilin_host SDL3::SDL3-static qilin_warnings)
    add_test(NAME qilin_devices_test COMMAND qilin_devices_test)
    set_tests_properties(qilin_devices_test PROPERTIES SKIP_RETURN_CODE 77)
    # A texture pack's PNGs, cut short or with a damaged header (runtime/tests/fuzz.hpp). No window, no GPU.
    add_executable(qilin_png_fuzz_test host/tests/png_fuzz_test.cpp)
    target_include_directories(qilin_png_fuzz_test PRIVATE runtime/tests)
    target_link_libraries(qilin_png_fuzz_test PRIVATE qilin_host SDL3::SDL3-static qilin_warnings)
    add_test(NAME qilin_png_fuzz_test COMMAND qilin_png_fuzz_test)
    set_tests_properties(qilin_png_fuzz_test PROPERTIES TIMEOUT 300)
    # The PNG reader and writer (image.hpp) against SDL's, with whole and damaged files.
    add_executable(qilin_image_test host/tests/image_test.cpp)
    target_link_libraries(qilin_image_test PRIVATE qilin_host SDL3::SDL3-static qilin_warnings)
    add_test(NAME qilin_image_test COMMAND qilin_image_test)
    set_tests_properties(qilin_image_test PROPERTIES TIMEOUT 60)
    # Frame times, the retrace rate a display is followed at, the next vblank, the surround decoder;
    # and a stick's dead zone and the press thresholds (no window, no GPU).
    add_executable(qilin_frame_times_test host/tests/frame_times_test.cpp)
    target_include_directories(qilin_frame_times_test PRIVATE host/include)
    target_link_libraries(qilin_frame_times_test PRIVATE qilin_warnings)
    add_test(NAME qilin_frame_times_test COMMAND qilin_frame_times_test)
    add_executable(qilin_menu_shortcut_test host/tests/menu_shortcut_test.cpp)
    target_include_directories(qilin_menu_shortcut_test PRIVATE host/include)
    target_link_libraries(qilin_menu_shortcut_test PRIVATE qilin_warnings)
    add_test(NAME qilin_menu_shortcut_test COMMAND qilin_menu_shortcut_test)
    add_executable(qilin_analog_test host/tests/analog_test.cpp)
    target_include_directories(qilin_analog_test PRIVATE host/include)
    target_link_libraries(qilin_analog_test PRIVATE qilin_warnings)
    add_test(NAME qilin_analog_test COMMAND qilin_analog_test)
    # More environment for the tests that open a Vulkan device (VAR=value;...): CI's LeakSanitizer
    # run preloads the driver, so the loader's dlclose at vkDestroyInstance doesn't unmap it before
    # the leak check, which then can't name (or suppress) what the driver keeps.
    set(QILIN_GRAPHICS_TEST_ENV "" CACHE STRING "Extra environment for the tests that draw (VAR=value;...)")
    if(QILIN_GRAPHICS_TEST_ENV)
        set_property(TEST ${avf_drawing_tests} APPEND PROPERTY ENVIRONMENT ${QILIN_GRAPHICS_TEST_ENV})
    endif()

    add_executable(flipper_threads_test flipper/tests/threads_test.cpp ${avf_src}/threads.cpp ${avf_src}/os.cpp
                   ${avf_src}/restart.cpp ${avf_src}/priority.cpp host/src/thread_priority.cpp ${ipl_font_dir}/ipl_font.cpp)  # (os.cpp's __OSReadROM)
    target_include_directories(flipper_threads_test PRIVATE ${avf_src} host/include)
    target_link_libraries(flipper_threads_test PRIVATE qilin_dol qilin_rt qilin_warnings)
    add_test(NAME flipper_threads_test COMMAND flipper_threads_test)
    # The thread model's tests: 0.3 s on an idle computer, 107 s measured (2026-12-17, Wii Sports) while a
    # parallel build (-j 32 on 16 cores) loaded every core: each guest thread switch waits for a host thread
    # to be woken. 300 s leaves room for a slower runner.
    set_tests_properties(flipper_threads_test PROPERTIES TIMEOUT 300)

    foreach(game IN LISTS AVF_GAMES)  # the same with each game's own SDK (os.cpp's facts, its table)
        add_test(NAME flipper_threads_test_${game} COMMAND flipper_threads_test)
        set_tests_properties(flipper_threads_test_${game} PROPERTIES TIMEOUT 300 ENVIRONMENT "THREADS_TEST_SDK=${AVF_${game}_ID}")
    endforeach()

    add_executable(flipper_background_test flipper/tests/background_test.cpp)
    target_include_directories(flipper_background_test PRIVATE ${avf_src})
    target_link_libraries(flipper_background_test PRIVATE qilin_warnings)
    add_test(NAME flipper_background_test COMMAND flipper_background_test)

    foreach(test settings input)
        add_executable(flipper_${test}_test flipper/tests/${test}_test.cpp ${avf_src}/${test}.cpp ${avf_src}/settings.cpp
                       host/src/cache_file.cpp)
        target_include_directories(flipper_${test}_test PRIVATE ${avf_src} host/include)
        target_link_libraries(flipper_${test}_test PRIVATE qilin_rt qilin_warnings)
        add_test(NAME flipper_${test}_test COMMAND flipper_${test}_test)
    endforeach()
    add_test(NAME flipper_settings_folder_test COMMAND flipper_settings_test --avf-ini-is-a-folder)
    set_tests_properties(flipper_settings_folder_test PROPERTIES PASS_REGULAR_EXPRESSION "avf.ini is a folder, not the settings file"
                         FAIL_REGULAR_EXPRESSION "FAIL")

    add_executable(flipper_card_test flipper/tests/card_test.cpp ${avf_src}/card.cpp ${avf_src}/later.cpp
                   ${avf_src}/save_history.cpp)
    target_include_directories(flipper_card_test PRIVATE ${avf_src} host/include)
    target_link_libraries(flipper_card_test PRIVATE qilin_dol qilin_rt qilin_warnings)
    add_test(NAME flipper_card_test COMMAND flipper_card_test)
    add_test(NAME flipper_card_off_thread_test COMMAND flipper_card_test --off-thread)  # its files on a thread of their own, as in play
    set_tests_properties(flipper_card_off_thread_test PROPERTIES TIMEOUT 120)
    if(WIN32)
        add_test(NAME flipper_card_deep_test COMMAND flipper_card_test --deep)  # a data folder past Windows' usual length limit
    endif()
    # What a release's region changes (50 Hz, its refresh, a save's letters), without a disc.
    add_executable(flipper_region_test flipper/tests/region_test.cpp)
    target_include_directories(flipper_region_test PRIVATE ${avf_src} host/include)
    target_link_libraries(flipper_region_test PRIVATE qilin_warnings)
    add_test(NAME flipper_region_test COMMAND flipper_region_test)
    # The player's own files, damaged or made up (runtime/tests/fuzz.hpp): saves, licence cards, settings, the sealed cache.
    add_executable(flipper_files_fuzz_test flipper/tests/files_fuzz_test.cpp ${avf_src}/card.cpp ${avf_src}/later.cpp
                   ${avf_src}/save_history.cpp ${avf_src}/settings.cpp ${avf_src}/triforce/card_reader.cpp host/src/cache_file.cpp)
    target_include_directories(flipper_files_fuzz_test PRIVATE ${avf_src} host/include runtime/tests)
    target_link_libraries(flipper_files_fuzz_test PRIVATE qilin_dol qilin_rt qilin_warnings)
    add_test(NAME flipper_files_fuzz_test COMMAND flipper_files_fuzz_test)
    set_tests_properties(flipper_files_fuzz_test PROPERTIES TIMEOUT 300)

    add_test(NAME flipper_threads_test_shutdown COMMAND flipper_threads_test)
    set_tests_properties(flipper_threads_test_shutdown PROPERTIES TIMEOUT 300 ENVIRONMENT THREADS_TEST_LEAVE=shutdown
                         PASS_REGULAR_EXPRESSION "the game chose the console's menu: closing" FAIL_REGULAR_EXPRESSION "FAIL")
    add_test(NAME flipper_threads_test_restart COMMAND flipper_threads_test)
    set_tests_properties(flipper_threads_test_restart PROPERTIES TIMEOUT 300 ENVIRONMENT THREADS_TEST_LEAVE=restart
                         PASS_REGULAR_EXPRESSION "all passed after OSResetSystem started the program again" FAIL_REGULAR_EXPRESSION "FAIL")

    add_executable(flipper_dsp_dma_test flipper/tests/dsp_dma_test.cpp host/src/dsp_core.cpp)
    target_include_directories(flipper_dsp_dma_test PRIVATE host/src)
    target_link_libraries(flipper_dsp_dma_test PRIVATE qilin_warnings)
    add_test(NAME flipper_dsp_dma_test COMMAND flipper_dsp_dma_test)

    # The audio DMA's registers and clock and the AI's sample counter (dsp.cpp), without the game's
    # microcode or a host device.
    add_executable(flipper_audio_dma_test flipper/tests/audio_dma_test.cpp ${avf_src}/dsp.cpp ${avf_src}/dsp_trace.cpp
                   ${avf_src}/dsp_no_ucode.cpp host/src/dsp_core.cpp host/src/dsp_ax.cpp)
    target_include_directories(flipper_audio_dma_test PRIVATE ${avf_src} host/src)
    target_link_libraries(flipper_audio_dma_test PRIVATE qilin_rt qilin_warnings)
    add_test(NAME flipper_audio_dma_test COMMAND flipper_audio_dma_test)
    add_test(NAME flipper_audio_stuck_interrupt COMMAND flipper_audio_dma_test stuck)
    set_tests_properties(flipper_audio_stuck_interrupt PROPERTIES TIMEOUT 60
        PASS_REGULAR_EXPRESSION "still raised after its handler ran 64 times")

    # The DSP's boot and control, driven as the console's OS does it; and what must stop with a message.
    add_executable(flipper_dsp_control_test flipper/tests/dsp_control_test.cpp ${avf_src}/dsp.cpp ${avf_src}/dsp_trace.cpp
                   host/src/dsp_core.cpp host/src/dsp_ax.cpp)
    target_include_directories(flipper_dsp_control_test PRIVATE ${avf_src} host/src)
    target_link_libraries(flipper_dsp_control_test PRIVATE qilin_rt qilin_warnings)
    add_test(NAME flipper_dsp_control_test COMMAND flipper_dsp_control_test)
    foreach(stop "name:12345678" "parameter:80F3D002" "place:00000123" "data:00000456" "program:62 bytes at 00100000" "rom:8123")
        string(REGEX REPLACE ":.*" "" what "${stop}")
        string(REGEX REPLACE "^[a-z]*:" "" text "${stop}")
        add_test(NAME flipper_dsp_control_${what} COMMAND flipper_dsp_control_test ${what})
        set_tests_properties(flipper_dsp_control_${what} PROPERTIES TIMEOUT 60 PASS_REGULAR_EXPRESSION "${text}")
    endforeach()

    # The DVD replacements over a small synthetic disc image (later.cpp: DVDCancelAsync's callback).
    add_executable(flipper_dvd_test flipper/tests/dvd_test.cpp ${avf_src}/dvd.cpp ${avf_src}/later.cpp ${avf_src}/priority.cpp host/src/thread_priority.cpp)
    target_include_directories(flipper_dvd_test PRIVATE ${avf_src} host/include)
    target_link_libraries(flipper_dvd_test PRIVATE qilin_dol qilin_rt qilin_disc qilin_warnings Threads::Threads)  # (dvd.cpp's reader thread)
    add_test(NAME flipper_dvd_test COMMAND flipper_dvd_test)

    # The other devices over synthetic guest memory (tests/device_harness.hpp stands in for the OS).
    add_executable(flipper_pad_test flipper/tests/pad_test.cpp ${avf_src}/pad.cpp ${avf_src}/later.cpp
                   ${avf_src}/latency.cpp)
    target_include_directories(flipper_pad_test PRIVATE ${avf_src})
    target_link_libraries(flipper_pad_test PRIVATE qilin_dol qilin_rt qilin_warnings)
    add_test(NAME flipper_pad_test COMMAND flipper_pad_test)
    # The Android touch controller's bridge (android_touch.cpp) without Android: what PADRead gets.
    add_executable(flipper_touch_test flipper/tests/touch_test.cpp ${avf_src}/android_touch.cpp)
    target_include_directories(flipper_touch_test PRIVATE ${avf_src} host/include)
    target_link_libraries(flipper_touch_test PRIVATE qilin_warnings)
    add_test(NAME flipper_touch_test COMMAND flipper_touch_test)
    # (With an ARAM block of its own: the real one is the audio layer's.)
    add_executable(flipper_ar_test flipper/tests/ar_test.cpp ${avf_src}/ar.cpp ${avf_src}/exi.cpp ${avf_src}/later.cpp)
    target_include_directories(flipper_ar_test PRIVATE ${avf_src})
    target_compile_definitions(flipper_ar_test PRIVATE AVF_DEVICES_STANDALONE)
    target_link_libraries(flipper_ar_test PRIVATE qilin_dol qilin_rt qilin_warnings)
    add_test(NAME flipper_ar_test COMMAND flipper_ar_test)
    add_test(NAME flipper_ar_free_test COMMAND flipper_ar_test --free-too-many)
    set_tests_properties(flipper_ar_free_test PROPERTIES PASS_REGULAR_EXPRESSION "ARFree with no block allocated" FAIL_REGULAR_EXPRESSION "FAIL")
    add_test(NAME flipper_exi_unwired_test COMMAND flipper_ar_test --unwired)
    set_tests_properties(flipper_exi_unwired_test PROPERTIES PASS_REGULAR_EXPRESSION "EXIGetID\\(1, 1\\): there is no such port" FAIL_REGULAR_EXPRESSION "FAIL")

    add_executable(flipper_save_history_test flipper/tests/save_history_test.cpp ${avf_src}/save_history.cpp)
    target_include_directories(flipper_save_history_test PRIVATE ${avf_src})
    target_link_libraries(flipper_save_history_test PRIVATE qilin_rt qilin_warnings)
    add_test(NAME flipper_save_history_test COMMAND flipper_save_history_test)

    add_executable(flipper_guest_clock_test flipper/tests/guest_clock_test.cpp)
    target_include_directories(flipper_guest_clock_test PRIVATE ${avf_src})
    target_link_libraries(flipper_guest_clock_test PRIVATE qilin_warnings Threads::Threads)
    add_test(NAME flipper_guest_clock_test COMMAND flipper_guest_clock_test)
    set_tests_properties(flipper_guest_clock_test PROPERTIES TIMEOUT 60)

    add_executable(flipper_pack_names_test flipper/tests/pack_names_test.cpp ${avf_src}/pack_names.cpp)
    target_include_directories(flipper_pack_names_test PRIVATE ${avf_src} host/include runtime/include)
    target_link_libraries(flipper_pack_names_test PRIVATE qilin_warnings)
    add_test(NAME flipper_pack_names_test COMMAND flipper_pack_names_test)

    # One copy of the game to a data folder (paths.hpp's lock).
    add_executable(flipper_folder_lock_test flipper/tests/folder_lock_test.cpp)
    target_link_libraries(flipper_folder_lock_test PRIVATE qilin_host qilin_warnings)
    add_test(NAME flipper_folder_lock_test COMMAND flipper_folder_lock_test)

    # The settings menu's words in five languages: a phrase in the code without a translation, places that
    # don't match, a letter the menu's font doesn't have, a label too wide for a phone. Named one by one.
    add_executable(flipper_menu_text_test flipper/tests/menu_text_test.cpp)
    target_include_directories(flipper_menu_text_test PRIVATE ${avf_src})
    target_link_libraries(flipper_menu_text_test PRIVATE qilin_imgui qilin_warnings)
    add_test(NAME flipper_menu_text_test COMMAND flipper_menu_text_test ${CMAKE_CURRENT_SOURCE_DIR}/flipper/src)
    set_tests_properties(flipper_menu_text_test PROPERTIES TIMEOUT 60)

    # F-Zero AX's cabinet: its boards, controls, card reader and saved memories, without the game.
    add_executable(flipper_triforce_test flipper/tests/triforce_test.cpp ${avf_triforce_sources} ${avf_src}/save_history.cpp)
    target_include_directories(flipper_triforce_test PRIVATE ${avf_src})
    target_link_libraries(flipper_triforce_test PRIVATE qilin_dol qilin_rt qilin_warnings Threads::Threads)
    add_test(NAME flipper_triforce_test COMMAND flipper_triforce_test)
    set_tests_properties(flipper_triforce_test PROPERTIES TIMEOUT 60)

    if(WIN32)  # the manifest at work: paths in any script through the narrow APIs
        add_executable(flipper_utf8_paths_test flipper/tests/utf8_paths_test.cpp)
        target_link_libraries(flipper_utf8_paths_test PRIVATE qilin_warnings)
        avf_manifest(flipper_utf8_paths_test)
        add_test(NAME flipper_utf8_paths_test COMMAND flipper_utf8_paths_test)
    endif()
    # The widened picture without the game: the setter's wrapper, which frames are wide, the HUD's placing.
    add_executable(flipper_enhance_test flipper/tests/enhance_test.cpp ${avf_src}/enhance.cpp ${avf_src}/hud.cpp
                   ${avf_src}/recorder.cpp ${avf_src}/latency.cpp ${avf_src}/texture.cpp ${avf_src}/pack_names.cpp ${avf_src}/priority.cpp host/src/thread_priority.cpp)
    target_include_directories(flipper_enhance_test PRIVATE ${avf_src} host/include)
    target_link_libraries(flipper_enhance_test PRIVATE qilin_dol qilin_rt qilin_host qilin_warnings)  # (texture.cpp's packs: PNG files)
    add_test(NAME flipper_enhance_test COMMAND flipper_enhance_test)

    # What stands in for the two Monkey Balls' own code beside their cameras (no game, no GPU).
    add_executable(flipper_monkeyball_test flipper/tests/monkeyball_test.cpp flipper/games/supermonkeyball.cpp flipper/games/supermonkeyball2.cpp
                   ${avf_src}/hud.cpp ${avf_src}/interp.cpp)
    target_include_directories(flipper_monkeyball_test PRIVATE ${avf_src} flipper/games host/include)
    target_link_libraries(flipper_monkeyball_test PRIVATE qilin_dol qilin_rt qilin_warnings)
    add_test(NAME flipper_monkeyball_test COMMAND flipper_monkeyball_test)

    # Pictures between frames: which older state a state's texture matrices blend from (frames made by hand; no GPU).
    add_executable(flipper_interp_test flipper/tests/interp_test.cpp ${avf_src}/interp.cpp)
    target_include_directories(flipper_interp_test PRIVATE ${avf_src} host/include)
    target_link_libraries(flipper_interp_test PRIVATE qilin_dol qilin_rt qilin_warnings)
    add_test(NAME flipper_interp_test COMMAND flipper_interp_test)
endif()

# The threads a picture waits for, ahead of the rest (thread_priority.hpp).
add_executable(qilin_thread_priority_test host/tests/thread_priority_test.cpp host/src/thread_priority.cpp)
target_include_directories(qilin_thread_priority_test PRIVATE host/include)
target_link_libraries(qilin_thread_priority_test PRIVATE qilin_warnings Threads::Threads ${CMAKE_DL_LIBS})
add_test(NAME qilin_thread_priority_test COMMAND qilin_thread_priority_test)
add_test(NAME qilin_thread_priority_off_test COMMAND qilin_thread_priority_test off)
set_tests_properties(qilin_thread_priority_off_test PROPERTIES ENVIRONMENT "QILIN_PRIORITY=normal")
