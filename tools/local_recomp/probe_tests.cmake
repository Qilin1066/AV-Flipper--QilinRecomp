# The hardware probe: the earlier register-by-register boot of a patched Qilin, kept as a side
# tool (docs/probe.md). Its libraries, two programs and tests, all named av-flipper-*, from src/,
# tests/ and this directory. Off by default; nothing the games' runtime builds depends on it.
#
# Included from the top CMakeLists.txt, after include(CTest) and the Vulkan block that makes
# qilin_volk:
#     include(tools/local_recomp/probe_tests.cmake)
#
#   cmake -S . -B build -DAVF_PROBE=ON
#   cmake --build build --config Release --target avf_probe
#   ctest --test-dir build -C Release -L avf_probe --output-on-failure
#
# (CMakeLists.txt beside this file is another project: tools/recompile.py configures it for one
# disc's lifted code.)
option(AVF_PROBE "Build the hardware probe's tools and tests (docs/probe.md)" OFF)
if(NOT AVF_PROBE)
    return()
endif()
if(ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "iOS")
    message(FATAL_ERROR "AVF_PROBE is for desktop systems")
endif()

cmake_path(SET avf_probe_root NORMALIZE "${CMAKE_CURRENT_LIST_DIR}/../..")
cmake_path(ABSOLUTE_PATH avf_probe_root NORMALIZE)
set(avf_probe_dir "${CMAKE_CURRENT_LIST_DIR}")
set(avf_probe_targets av-flipper-dol-loader av-flipper-guest-memory av-flipper-guest-bus av-flipper-dol)

add_library(av-flipper-dol-loader STATIC "${avf_probe_root}/src/dol.cpp")
target_include_directories(av-flipper-dol-loader PUBLIC "${avf_probe_root}/src")

add_library(av-flipper-guest-memory STATIC "${avf_probe_root}/src/guest_memory.cpp")
target_include_directories(av-flipper-guest-memory PUBLIC "${avf_probe_root}/src")

add_library(av-flipper-guest-bus STATIC "${avf_probe_root}/src/guest_bus.cpp")
target_link_libraries(av-flipper-guest-bus PUBLIC av-flipper-guest-memory)

add_executable(av-flipper-dol "${avf_probe_root}/src/dol_main.cpp")
target_link_libraries(av-flipper-dol PRIVATE av-flipper-dol-loader)
if(MINGW)
    target_link_options(av-flipper-dol PRIVATE -municode)
endif()

# The offscreen Vulkan check uses the Vulkan headers and volk the runtime is built with.
if(TARGET qilin_volk)
    add_executable(av-flipper-vulkan "${avf_probe_root}/src/vulkan_probe.cpp")
    target_link_libraries(av-flipper-vulkan PRIVATE qilin_volk)
    list(APPEND avf_probe_targets av-flipper-vulkan)
else()
    message(STATUS "AVF_PROBE: no qilin_volk (QILIN_VULKAN is OFF), so the probe's Vulkan checks are left out")
endif()

if(BUILD_TESTING)
    set(avf_probe_tests "")

    # av-flipper-<name>-test from <source>, linked with the libraries named after it.
    function(avf_probe_test name source)
        add_executable(av-flipper-${name}-test ${source})
        target_link_libraries(av-flipper-${name}-test PRIVATE ${ARGN})
        add_test(NAME av-flipper-${name} COMMAND av-flipper-${name}-test)
        set(avf_probe_targets ${avf_probe_targets} av-flipper-${name}-test PARENT_SCOPE)
        set(avf_probe_tests ${avf_probe_tests} av-flipper-${name} PARENT_SCOPE)
    endfunction()

    add_executable(av-flipper-dol-test "${avf_probe_root}/tests/dol_test.cpp")
    target_link_libraries(av-flipper-dol-test PRIVATE av-flipper-dol-loader)
    add_test(NAME av-flipper-dol-loader COMMAND av-flipper-dol-test)
    list(APPEND avf_probe_targets av-flipper-dol-test)
    list(APPEND avf_probe_tests av-flipper-dol-loader)

    avf_probe_test(guest-memory "${avf_probe_root}/tests/guest_memory_test.cpp" av-flipper-guest-memory)
    avf_probe_test(guest-bus "${avf_probe_root}/tests/guest_bus_test.cpp" av-flipper-guest-bus)
    avf_probe_test(boot-memory "${avf_probe_dir}/boot_memory.test.cpp" av-flipper-guest-memory)
    target_sources(av-flipper-boot-memory-test PRIVATE "${avf_probe_dir}/boot_memory.cpp")
    foreach(name IN ITEMS data-cache l2-cache vector-snapshot processor-interface memory-interface dsp-control
                          audio-control exi-control video-clock serial-poll serial-control serial-ram
                          serial-disconnected)
        string(REPLACE "-" "_" file "${name}")
        avf_probe_test(gekko-${name} "${avf_probe_dir}/gekko_${file}.test.cpp" av-flipper-guest-bus)
    endforeach()

    find_package(Python3 3.11 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME av-flipper-dol-parity
            COMMAND ${CMAKE_COMMAND} -E env "AV_FLIPPER_NATIVE_DOL=$<TARGET_FILE:av-flipper-dol>"
                    "${Python3_EXECUTABLE}" -m unittest discover -s tests -p test_dol_parity.py -v)
        set_tests_properties(av-flipper-dol-parity PROPERTIES WORKING_DIRECTORY "${avf_probe_root}")
        list(APPEND avf_probe_tests av-flipper-dol-parity)
    endif()

    if(TARGET av-flipper-vulkan)
        add_test(NAME av-flipper-vulkan-offscreen COMMAND av-flipper-vulkan --self-test)
        add_test(NAME av-flipper-vulkan-colors COMMAND av-flipper-vulkan --self-test-colors 1175C389 E63A20A7)
        set(avf_probe_drawing av-flipper-vulkan-offscreen av-flipper-vulkan-colors)
        if(Python3_Interpreter_FOUND)
            add_test(NAME av-flipper-vulkan-frame
                COMMAND "${Python3_EXECUTABLE}" "${avf_probe_root}/tests/check_vulkan_frame.py"
                        "$<TARGET_FILE:av-flipper-vulkan>")
            list(APPEND avf_probe_drawing av-flipper-vulkan-frame)
        endif()
        # 77: no Vulkan 1.3 device here.
        set_tests_properties(${avf_probe_drawing} PROPERTIES SKIP_RETURN_CODE 77)
        list(APPEND avf_probe_tests ${avf_probe_drawing})
    endif()
    set_tests_properties(${avf_probe_tests} PROPERTIES LABELS avf_probe TIMEOUT 120)
endif()

foreach(target IN LISTS avf_probe_targets)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endforeach()
add_custom_target(avf_probe DEPENDS ${avf_probe_targets})
