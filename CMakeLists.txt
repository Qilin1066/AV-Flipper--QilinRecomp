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

add_executable(av-flipper-vulkan src/vulkan_probe.cpp)
set_target_properties(av-flipper-vulkan PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS NO
)
target_link_libraries(av-flipper-vulkan PRIVATE volk::volk)
if(MSVC)
    target_compile_options(av-flipper-vulkan PRIVATE /W4)
else()
    target_compile_options(av-flipper-vulkan PRIVATE -Wall -Wextra -Wpedantic)
endif()

include(CTest)
if(BUILD_TESTING)
    add_test(NAME av-flipper-vulkan-offscreen COMMAND av-flipper-vulkan --self-test)
    set_tests_properties(av-flipper-vulkan-offscreen PROPERTIES SKIP_RETURN_CODE 77)
endif()
