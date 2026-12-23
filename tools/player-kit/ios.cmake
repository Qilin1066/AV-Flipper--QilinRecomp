# The iOS kit's CMake side (iPadOS and iOS, as Toy Commander QilinRecomp's
# tools/player-kit/ios.cmake): included from kit.cmake when CMAKE_SYSTEM_NAME is
# iOS, for a device (CMAKE_OSX_SYSROOT=iphoneos) or the Simulator
# (iphonesimulator), arm64 only. tools/player-kit/package-ios-kit.sh lays the
# kit out; the Mac download carries it for the launcher's "Play on iPad".
#
# One archive for the four games, libavf_ios_kit.a: everything they share (the
# runtime, as avf_kit_main compiles it, the host layer, SDL3, Dear ImGui, volk
# and MoltenVK's static library), each game's own lib<game>_ios.a (which game the
# app is; the launcher merges it into the lifted code's), and build-flags.txt, which the Mac launcher
# compiles the player's lifted code with (xcrun --sdk iphoneos clang++). The
# app around them is the kit's Xcode project (tools/player-kit/ios), which
# links the two archives; main is the kit's (SDL's, which starts UIKit and
# calls flipper/src/main.cpp's).

# MoltenVK's static library for the SDK being built for, from its release
# (MoltenVK.xcframework's ios-arm64 folder, or the Simulator's thinned to
# arm64): merged into the kit's archive, so the app needs no framework of its own.
set(QILIN_MOLTENVK_STATIC "" CACHE FILEPATH "MoltenVK's libMoltenVK.a for this SDK (its release's static MoltenVK.xcframework)")

if(NOT CMAKE_OSX_ARCHITECTURES STREQUAL "arm64")
    message(FATAL_ERROR "the iOS kit is arm64 only: configure it with -DCMAKE_OSX_ARCHITECTURES=arm64")
endif()
if(NOT QILIN_MOLTENVK_STATIC OR NOT EXISTS "${QILIN_MOLTENVK_STATIC}")
    message(FATAL_ERROR "the iOS kit needs MoltenVK's static library: -DQILIN_MOLTENVK_STATIC=<MoltenVK.xcframework/.../libMoltenVK.a>")
endif()
# The device's SDK or the Simulator's: the lifted code's target.
if(CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
    set(ios_target "arm64-apple-ios${CMAKE_OSX_DEPLOYMENT_TARGET}-simulator")
    set(ios_sdk iphonesimulator)
else()
    set(ios_target "arm64-apple-ios${CMAKE_OSX_DEPLOYMENT_TARGET}")
    set(ios_sdk iphoneos)
endif()
# Apple's libtool merges archives and objects (Apple's ar has no MRI scripts), as for macOS.
find_program(QILIN_APPLE_LIBTOOL NAMES libtool PATHS /usr/bin NO_DEFAULT_PATH REQUIRED)
set(ios_kit_dir "${CMAKE_BINARY_DIR}/ios-kit")
set(ios_kit_archive "${ios_kit_dir}/lib/libavf_ios_kit.a")
set(inputs)
foreach(library IN LISTS kit_libraries)
    list(APPEND inputs "$<TARGET_FILE:${library}>")
endforeach()
add_custom_command(OUTPUT "${ios_kit_archive}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${ios_kit_dir}/lib"
    COMMAND "${CMAKE_COMMAND}" -E rm -f "${ios_kit_archive}"
    COMMAND "${QILIN_APPLE_LIBTOOL}" -static -no_warning_for_no_symbols -o "${ios_kit_archive}" ${inputs}
            "$<TARGET_OBJECTS:avf_kit_main>" "${QILIN_MOLTENVK_STATIC}"
    DEPENDS avf_kit_main ${kit_libraries} "$<TARGET_OBJECTS:avf_kit_main>" "${QILIN_MOLTENVK_STATIC}"
    COMMENT "Merging the iOS kit's libraries (${ios_sdk})" VERBATIM COMMAND_EXPAND_LISTS)
set(ios_game_archives)
foreach(game IN LISTS AVF_GAMES)
    set(ios_game_archive "${ios_kit_dir}/lib/lib${game}_ios.a")
    add_custom_command(OUTPUT "${ios_game_archive}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${ios_kit_dir}/lib"
        COMMAND "${CMAKE_COMMAND}" -E copy "$<TARGET_FILE:avf_game_${game}>" "${ios_game_archive}"
        DEPENDS avf_game_${game} "$<TARGET_FILE:avf_game_${game}>" VERBATIM)
    list(APPEND ios_game_archives "${ios_game_archive}")
endforeach()
add_custom_target(avf_ios_kit ALL DEPENDS "${ios_kit_archive}" ${ios_game_archives})
# Read by the Mac launcher (launcher/ios_install.cpp): `name = value` lines, $kit
# the ios-kit folder. The player's lifted code (the Mac build's work/gen: the
# game's, its REL modules' and the DSP microcode's) is compiled with these and
# archived with the game's own library (game_lib, $game its name) into one, which the Xcode project links with the
# kit's (QILIN_LIFTED_LIB, QILIN_KIT_LIB). No native line: the code runs on
# every arm64 iPad and iPhone the iOS version runs on.
file(WRITE "${ios_kit_dir}/build-flags.txt"
    "# Written by CMake for the iOS kit (tools/player-kit/ios.cmake): ${ios_sdk}, arm64.\n"
    "sdk = ${ios_sdk}\n"
    "cxxflags = -target ${ios_target} ${kit_cxxflags}\n"
    "kit_lib = lib/libavf_ios_kit.a\n"
    "game_lib = lib/lib$game_ios.a\n")
