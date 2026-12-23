cmake_minimum_required(VERSION 3.28)
set(CMAKE_OSX_DEPLOYMENT_TARGET "15.0" CACHE STRING "Minimum iOS version")
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
# Leave selection of a signing team to the developer deploying to a device.
set(CMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED NO CACHE STRING "Enable signing in Xcode")
project(OpenPAL4 LANGUAGES C CXX OBJC OBJCXX)
include(../apple/version.cmake)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS" OR NOT CMAKE_OSX_SYSROOT MATCHES "[iI][pP]hone[Oo][Ss]")
    message(FATAL_ERROR "Configure with -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos for a physical device")
endif()
if(NOT CMAKE_OSX_ARCHITECTURES STREQUAL "arm64")
    message(FATAL_ERROR "Use -DCMAKE_OSX_ARCHITECTURES=arm64 for the iOS player")
endif()
set(BUILD_TESTING OFF CACHE BOOL "Do not build host tests for iOS")
include(dependencies.cmake)

set(PAL4_IOS ON)
add_compile_definitions(PAL4_IOS=1)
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

add_executable(OpenPAL4 MACOSX_BUNDLE player_host.mm ios_panel.mm
    ../../core/launcher/data_import.cpp
    ../android/app/src/main/cpp/bink_decoder.cpp
    ../android/app/src/main/cpp/android_vulkan_title_settings.cpp)
pal4_add_sdl_vulkan_player(OpenPAL4)
target_compile_definitions(OpenPAL4 PRIVATE PAL4_TEST_VERSION="${PAL4_APPLE_VERSION}-c${PAL4_APPLE_BUILD}-ios-vulkan")
set_source_files_properties(player_host.mm ios_panel.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_link_libraries(OpenPAL4 PRIVATE SDL2::SDL2main SDL2_mixer::SDL2_mixer-static
    pal4_ios_ffmpeg "-framework UniformTypeIdentifiers" "-framework CoreMotion")
# SDL's UIKit Vulkan loader locates this entry point via dlsym(RTLD_DEFAULT).
target_link_options(OpenPAL4 PRIVATE "LINKER:-u,_vkGetInstanceProcAddr" "LINKER:-export_dynamic")
set(PAL4_IOS_BUNDLE_ID "org.openpal4.ios" CACHE STRING "iOS application identifier")
set_target_properties(OpenPAL4 PROPERTIES
    OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED YES
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in"
    MACOSX_BUNDLE_GUI_IDENTIFIER "${PAL4_IOS_BUNDLE_ID}"
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${PAL4_IOS_BUNDLE_ID}"
    XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
    XCODE_ATTRIBUTE_SUPPORTED_PLATFORMS iphoneos)
include(../apple/app_icon.cmake)
pal4_add_app_icon(OpenPAL4)
add_dependencies(OpenPAL4 pal4-vulkan-atomic-shaders pal4_ios_ffmpeg_build)
get_target_property(shader_dir pal4-vulkan-atomic-shaders BINARY_DIR)
foreach(shader atomic_basic.vert atomic_basic.frag combat_oldtv.frag scene_invert.frag scene_blur.frag)
    set(spv "${shader_dir}/${shader}.spv")
    set_source_files_properties("${spv}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_sources(OpenPAL4 PRIVATE "${spv}")
endforeach()
