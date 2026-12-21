cmake_minimum_required(VERSION 3.25)
project(AVFlipper VERSION 0.1.0 LANGUAGES C CXX)

include(FetchContent)
FetchContent_Declare(VulkanHeaders
    GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
    GIT_TAG 6802bb4733b63ed5efd3adb308a6c885ef180ea1
)
FetchContent_Declare(volk
    GIT_REPOSITORY https://github.com/zeux/volk.git
    GIT_TAG 54fc0d7a72887cbfc5b030d26897b2b40ac53fb8
)
set(VOLK_PULL_IN_VULKAN OFF)
FetchContent_MakeAvailable(VulkanHeaders volk)
target_link_libraries(volk PUBLIC Vulkan::Headers)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED YES)
set(CMAKE_CXX_EXTENSIONS NO)

add_library(av-flipper-dol-loader STATIC src/dol.cpp)
target_include_directories(av-flipper-dol-loader PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")

add_library(av-flipper-guest-memory STATIC src/guest_memory.cpp)
target_include_directories(av-flipper-guest-memory PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")

add_library(av-flipper-guest-bus STATIC src/guest_bus.cpp)
target_link_libraries(av-flipper-guest-bus PUBLIC av-flipper-guest-memory)

add_executable(av-flipper-dol src/dol_main.cpp)
target_link_libraries(av-flipper-dol PRIVATE av-flipper-dol-loader)
if(MINGW)
    target_link_options(av-flipper-dol PRIVATE -municode)
endif()

add_executable(av-flipper-vulkan src/vulkan_probe.cpp)
target_link_libraries(av-flipper-vulkan PRIVATE volk::volk)
foreach(target IN ITEMS av-flipper-dol-loader av-flipper-guest-memory av-flipper-guest-bus
                        av-flipper-dol av-flipper-vulkan)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endforeach()

include(CTest)
if(BUILD_TESTING)
    add_executable(av-flipper-dol-test tests/dol_test.cpp)
    target_link_libraries(av-flipper-dol-test PRIVATE av-flipper-dol-loader)
    add_test(NAME av-flipper-dol-loader COMMAND av-flipper-dol-test)

    add_executable(av-flipper-guest-memory-test tests/guest_memory_test.cpp)
    target_link_libraries(av-flipper-guest-memory-test PRIVATE av-flipper-guest-memory)
    add_test(NAME av-flipper-guest-memory COMMAND av-flipper-guest-memory-test)

    add_executable(av-flipper-guest-bus-test tests/guest_bus_test.cpp)
    target_link_libraries(av-flipper-guest-bus-test PRIVATE av-flipper-guest-bus)
    add_test(NAME av-flipper-guest-bus COMMAND av-flipper-guest-bus-test)

    add_executable(av-flipper-boot-memory-test
        tools/local_recomp/boot_memory.cpp tools/local_recomp/boot_memory.test.cpp)
    target_link_libraries(av-flipper-boot-memory-test PRIVATE av-flipper-guest-memory)
    add_test(NAME av-flipper-boot-memory COMMAND av-flipper-boot-memory-test)

    add_executable(av-flipper-gekko-data-cache-test tools/local_recomp/gekko_data_cache.test.cpp)
    add_test(NAME av-flipper-gekko-data-cache COMMAND av-flipper-gekko-data-cache-test)

    add_executable(av-flipper-gekko-l2-cache-test tools/local_recomp/gekko_l2_cache.test.cpp)
    add_test(NAME av-flipper-gekko-l2-cache COMMAND av-flipper-gekko-l2-cache-test)

    add_executable(av-flipper-gekko-vector-snapshot-test tools/local_recomp/gekko_vector_snapshot.test.cpp)
    add_test(NAME av-flipper-gekko-vector-snapshot COMMAND av-flipper-gekko-vector-snapshot-test)

    add_executable(av-flipper-gekko-processor-interface-test tools/local_recomp/gekko_processor_interface.test.cpp)
    target_link_libraries(av-flipper-gekko-processor-interface-test PRIVATE av-flipper-guest-bus)
    add_test(NAME av-flipper-gekko-processor-interface COMMAND av-flipper-gekko-processor-interface-test)

    add_executable(av-flipper-gekko-memory-interface-test tools/local_recomp/gekko_memory_interface.test.cpp)
    target_link_libraries(av-flipper-gekko-memory-interface-test PRIVATE av-flipper-guest-bus)
    add_test(NAME av-flipper-gekko-memory-interface COMMAND av-flipper-gekko-memory-interface-test)

    add_executable(av-flipper-gekko-dsp-control-test tools/local_recomp/gekko_dsp_control.test.cpp)
    target_link_libraries(av-flipper-gekko-dsp-control-test PRIVATE av-flipper-guest-bus)
    add_test(NAME av-flipper-gekko-dsp-control COMMAND av-flipper-gekko-dsp-control-test)

    add_executable(av-flipper-gekko-audio-control-test tools/local_recomp/gekko_audio_control.test.cpp)
    target_link_libraries(av-flipper-gekko-audio-control-test PRIVATE av-flipper-guest-bus)
    add_test(NAME av-flipper-gekko-audio-control COMMAND av-flipper-gekko-audio-control-test)

    add_executable(av-flipper-gekko-exi-control-test tools/local_recomp/gekko_exi_control.test.cpp)
    target_link_libraries(av-flipper-gekko-exi-control-test PRIVATE av-flipper-guest-bus)
    add_test(NAME av-flipper-gekko-exi-control COMMAND av-flipper-gekko-exi-control-test)

    add_executable(av-flipper-gekko-video-clock-test tools/local_recomp/gekko_video_clock.test.cpp)
    target_link_libraries(av-flipper-gekko-video-clock-test PRIVATE av-flipper-guest-bus)
    add_test(NAME av-flipper-gekko-video-clock COMMAND av-flipper-gekko-video-clock-test)

    add_executable(av-flipper-gekko-serial-poll-test tools/local_recomp/gekko_serial_poll.test.cpp)
    target_link_libraries(av-flipper-gekko-serial-poll-test PRIVATE av-flipper-guest-bus)
    add_test(NAME av-flipper-gekko-serial-poll COMMAND av-flipper-gekko-serial-poll-test)

    add_executable(av-flipper-gekko-serial-control-test tools/local_recomp/gekko_serial_control.test.cpp)
    target_link_libraries(av-flipper-gekko-serial-control-test PRIVATE av-flipper-guest-bus)
    add_test(NAME av-flipper-gekko-serial-control COMMAND av-flipper-gekko-serial-control-test)

    add_executable(av-flipper-gekko-serial-ram-test tools/local_recomp/gekko_serial_ram.test.cpp)
    target_link_libraries(av-flipper-gekko-serial-ram-test PRIVATE av-flipper-guest-bus)
    add_test(NAME av-flipper-gekko-serial-ram COMMAND av-flipper-gekko-serial-ram-test)

    add_executable(av-flipper-gekko-serial-disconnected-test tools/local_recomp/gekko_serial_disconnected.test.cpp)
    target_link_libraries(av-flipper-gekko-serial-disconnected-test PRIVATE av-flipper-guest-bus)
    add_test(NAME av-flipper-gekko-serial-disconnected COMMAND av-flipper-gekko-serial-disconnected-test)

    find_package(Python3 3.11 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME av-flipper-dol-parity
            COMMAND ${CMAKE_COMMAND} -E env "AV_FLIPPER_NATIVE_DOL=$<TARGET_FILE:av-flipper-dol>"
                    "${Python3_EXECUTABLE}" -m unittest discover -s tests -p test_dol_parity.py -v
        )
        set_tests_properties(av-flipper-dol-parity PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

        add_test(NAME av-flipper-vulkan-frame
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_vulkan_frame.py"
                    "$<TARGET_FILE:av-flipper-vulkan>"
        )
        set_tests_properties(av-flipper-vulkan-frame PROPERTIES SKIP_RETURN_CODE 77)
    endif()

    add_test(NAME av-flipper-vulkan-offscreen COMMAND av-flipper-vulkan --self-test)
    add_test(NAME av-flipper-vulkan-colors
        COMMAND av-flipper-vulkan --self-test-colors 1175C389 E63A20A7)
    set_tests_properties(av-flipper-vulkan-offscreen av-flipper-vulkan-colors PROPERTIES SKIP_RETURN_CODE 77)
endif()
