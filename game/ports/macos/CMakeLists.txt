cmake_minimum_required(VERSION 3.26)
project(OpenPAL4 LANGUAGES C CXX OBJCXX)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    message(FATAL_ERROR "Use a macOS toolchain for the macOS player")
endif()
find_package(SDL2 CONFIG REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(MIXER REQUIRED IMPORTED_TARGET SDL2_mixer>=2.6)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavformat libavcodec libavutil libswscale libswresample)

set(PAL4_DESKTOP_MACOS ON)
option(PAL4_MODERN_GAMEPAD "Camera-relative analog movement" ON)
foreach(component LIBRW SCENE RMLUI SDL PLAYER)
    set(PAL4_VULKAN_${component} ON)
endforeach()
add_subdirectory(../../render/vulkan vulkan EXCLUDE_FROM_ALL)
include(../../app/sdl/vulkan_player_platform.cmake)
include(../../app/sdl/global_state.cmake)
include(../../app/sdl/vulkan_player.cmake)
pal4_add_vulkan_player_platform()
pal4_add_sdl_global_state(SDL2::SDL2)
target_compile_definitions(pal4_vulkan_player_platform PUBLIC PAL4_DESKTOP_MACOS=1)

add_executable(OpenPAL4 MACOSX_BUNDLE player_host.cpp resource_import.mm
    ../../core/launcher/data_import.cpp ../android/app/src/main/cpp/bink_decoder.cpp)
set_source_files_properties(resource_import.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
pal4_add_sdl_vulkan_player(OpenPAL4)
target_compile_definitions(OpenPAL4 PRIVATE PAL4_TEST_VERSION="macos-vulkan")
target_link_libraries(OpenPAL4 PRIVATE PkgConfig::MIXER PkgConfig::FFMPEG
    "-framework AppKit" "-framework UniformTypeIdentifiers")
set_target_properties(OpenPAL4 PROPERTIES
    OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED YES
    MACOSX_BUNDLE_GUI_IDENTIFIER "org.openpal4.macos"
    MACOSX_BUNDLE_BUNDLE_NAME "OpenPAL4"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "0.1.0"
    MACOSX_BUNDLE_BUNDLE_VERSION "3")
include(../apple/app_icon.cmake)
pal4_add_app_icon(OpenPAL4)
add_dependencies(OpenPAL4 pal4-vulkan-atomic-shaders)
get_target_property(shader_dir pal4-vulkan-atomic-shaders BINARY_DIR)
foreach(shader atomic_basic.vert atomic_basic.frag combat_oldtv.frag scene_invert.frag scene_blur.frag)
    set(spv "${shader_dir}/${shader}.spv")
    set_source_files_properties("${spv}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_sources(OpenPAL4 PRIVATE "${spv}")
endforeach()
