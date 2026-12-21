cmake_minimum_required(VERSION 3.25)
project(AVFlipperLocalRecomp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED YES)
set(CMAKE_CXX_EXTENSIONS NO)

cmake_path(CONVERT "${AV_FLIPPER_GENERATED}" TO_CMAKE_PATH_LIST AV_FLIPPER_GENERATED NORMALIZE)
cmake_path(CONVERT "${AV_FLIPPER_QILIN_RUNTIME}" TO_CMAKE_PATH_LIST AV_FLIPPER_QILIN_RUNTIME NORMALIZE)

if(NOT EXISTS "${AV_FLIPPER_GENERATED}/functions.hpp")
    message(FATAL_ERROR "AV_FLIPPER_GENERATED must point to locally generated Qilin C++.")
endif()
if(NOT EXISTS "${AV_FLIPPER_QILIN_RUNTIME}/include/qilin/rt/system.hpp")
    message(FATAL_ERROR "AV_FLIPPER_QILIN_RUNTIME must be the matching local Qilin runtime checkout.")
endif()

file(GLOB generated_sources CONFIGURE_DEPENDS "${AV_FLIPPER_GENERATED}/*.cpp")
add_library(av-flipper-translated OBJECT ${generated_sources})
target_include_directories(av-flipper-translated PUBLIC
    "${AV_FLIPPER_GENERATED}"
    "${AV_FLIPPER_QILIN_RUNTIME}/include"
)
option(AV_FLIPPER_COMPACT_TRANSLATION "Omit debug information from generated translation units" OFF)
if(AV_FLIPPER_COMPACT_TRANSLATION)
    if(MSVC)
        set_property(TARGET av-flipper-translated PROPERTY MSVC_DEBUG_INFORMATION_FORMAT "")
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(av-flipper-translated PRIVATE -g0)
    endif()
endif()
if(MSVC)
    target_compile_options(av-flipper-translated PRIVATE /bigobj)
    if(DEFINED AV_FLIPPER_COMPILER_JOBS AND AV_FLIPPER_COMPILER_JOBS GREATER 1)
        target_compile_options(av-flipper-translated PRIVATE "/MP${AV_FLIPPER_COMPILER_JOBS}")
    endif()
endif()

add_executable(av-flipper-link-check ../dol_link_check.cpp)
target_link_libraries(av-flipper-link-check PRIVATE av-flipper-translated)

set(runtime "${AV_FLIPPER_QILIN_RUNTIME}/src")
add_executable(av-flipper-entry-probe
    entry_probe.cpp
    boot_memory.cpp
    ../../src/dol.cpp
    ../../src/guest_bus.cpp
    ../../src/guest_memory.cpp
    "${runtime}/memory.cpp"
    "${runtime}/system.cpp"
    "${runtime}/report.cpp"
    "${runtime}/file.cpp"
)
target_include_directories(av-flipper-entry-probe PRIVATE ../../src)
target_link_libraries(av-flipper-entry-probe PRIVATE av-flipper-translated)
if(MSVC AND AV_FLIPPER_COMPACT_TRANSLATION)
    target_link_options(av-flipper-link-check PRIVATE /INCREMENTAL:NO)
    target_link_options(av-flipper-entry-probe PRIVATE /INCREMENTAL:NO)
endif()
if(MINGW)
    target_link_options(av-flipper-entry-probe PRIVATE -municode)
endif()
