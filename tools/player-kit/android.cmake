# The experimental Android kit's CMake side (as Mario Kart: Double Dash!!
# QilinRecomp's): included from kit.cmake when building with the Android NDK's
# toolchain (arm64-v8a), which then stops there. The Android download
# (package-android.py) holds no lifted game code: the phone lifts it from the
# player's own disc and links it with this runtime (DeviceBuild.java), or their
# PC does, into a personal APK (android/build-apk.py,
# android/app/src/main/cpp/CMakeLists.txt).
#
# One archive for the four games, libavf_android_kit.a: their shared runtime (avf_kit_main, as
# kit.cmake compiles it, android_touch.cpp included) and every library it links
# (the host layer, SDL3 with its Java side's native methods, Dear ImGui, volk);
# and each game's own, lib<game>.a (avf_game_<game>: which game the library is).
function(qilin_player_kit_android)
    set(archive "${CMAKE_BINARY_DIR}/android-kit/lib/libavf_android_kit.a")
    # llvm-ar reads MRI scripts: the libraries and the runtime's objects in one archive.
    set(mri "CREATE ${archive}\n")
    foreach(library IN LISTS kit_libraries)
        string(APPEND mri "ADDLIB $<TARGET_FILE:${library}>\n")
    endforeach()
    string(APPEND mri "ADDMOD $<JOIN:$<TARGET_OBJECTS:avf_kit_main>,\nADDMOD >\nSAVE\nEND\n")
    file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/android-kit/merge.mri" CONTENT "${mri}")
    add_custom_command(OUTPUT "${archive}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_BINARY_DIR}/android-kit/lib"
        COMMAND "${CMAKE_COMMAND}" "-DAR=${CMAKE_AR}" "-DMRI=${CMAKE_BINARY_DIR}/android-kit/merge.mri" "-DOUT=${archive}"
                -P "${CMAKE_SOURCE_DIR}/tools/player-kit/merge.cmake"
        DEPENDS avf_kit_main ${kit_libraries} "$<TARGET_OBJECTS:avf_kit_main>" "${CMAKE_BINARY_DIR}/android-kit/merge.mri"
        COMMENT "Merging the Android kit's libraries" VERBATIM)
    set(game_archives)
    foreach(game IN LISTS AVF_GAMES)
        set(game_archive "${CMAKE_BINARY_DIR}/android-kit/lib/lib${game}.a")
        add_custom_command(OUTPUT "${game_archive}"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_BINARY_DIR}/android-kit/lib"
            COMMAND "${CMAKE_COMMAND}" -E copy "$<TARGET_FILE:avf_game_${game}>" "${game_archive}"
            DEPENDS avf_game_${game} "$<TARGET_FILE:avf_game_${game}>" VERBATIM)
        list(APPEND game_archives "${game_archive}")
    endforeach()
    add_custom_target(avf_android_kit DEPENDS "${archive}" ${game_archives})
    # Each game's archives linked as the app links them, with stand-ins for the lifted code (the game's
    # empty tables, the DSP's empty microcode table): the kit is complete. Whole-archive keeps SDL's
    # JNI entry points as well as SDL_main: the Java activity loads this single library, not a
    # separate SDL one. 16 KB pages, as Android 15's devices may have.
    foreach(game IN LISTS AVF_GAMES)
        add_library(${game}_android_link_check SHARED ${CMAKE_SOURCE_DIR}/tools/player-kit/link_check.cpp ${avf_src}/dsp_no_ucode.cpp)
        target_include_directories(${game}_android_link_check PRIVATE ${CMAKE_SOURCE_DIR}/runtime/include ${CMAKE_SOURCE_DIR}/host/src)
        target_link_libraries(${game}_android_link_check PRIVATE "-Wl,--whole-archive"
                              "${CMAKE_BINARY_DIR}/android-kit/lib/lib${game}.a" "${archive}" "-Wl,--no-whole-archive" SDL3::SDL3-static)
        target_link_options(${game}_android_link_check PRIVATE -Wl,--no-undefined -Wl,-z,max-page-size=16384)
        add_dependencies(${game}_android_link_check avf_android_kit)
    endforeach()
endfunction()
