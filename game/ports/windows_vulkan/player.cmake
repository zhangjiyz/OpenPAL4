# Windows executable and its redistributable runtime files.
if(NOT TARGET pal4_vulkan_player_platform)
    message(FATAL_ERROR "PAL4_VULKAN_PLAYER requires PAL4_VULKAN_SCENE, PAL4_VULKAN_RMLUI and PAL4_VULKAN_SDL")
endif()
set(PAL4_SDL_MIXER_ROOT "" CACHE PATH "SDL2_mixer 2.x VC development package root")
set(PAL4_MPV_ROOT "" CACHE PATH "libmpv development package root")
find_path(PAL4_SDL_MIXER_INCLUDE SDL_mixer.h HINTS "${PAL4_SDL_MIXER_ROOT}/include" REQUIRED)
find_library(PAL4_SDL_MIXER_LIBRARY NAMES SDL2_mixer HINTS "${PAL4_SDL_MIXER_ROOT}/lib/x64" REQUIRED)
find_file(PAL4_SDL_MIXER_DLL NAMES SDL2_mixer.dll HINTS "${PAL4_SDL_MIXER_ROOT}/lib/x64" REQUIRED)
find_path(PAL4_MPV_INCLUDE mpv/client.h HINTS "${PAL4_MPV_ROOT}/include" REQUIRED)
find_library(PAL4_MPV_LIBRARY NAMES mpv libmpv mpv-2 HINTS "${PAL4_MPV_ROOT}/lib" "${PAL4_MPV_ROOT}" REQUIRED)
find_file(PAL4_MPV_DLL NAMES libmpv-2.dll mpv-2.dll HINTS "${PAL4_MPV_ROOT}" "${PAL4_MPV_ROOT}/bin" REQUIRED)
include(../../app/sdl/global_state.cmake)
include(../../app/sdl/vulkan_player.cmake)
pal4_add_sdl_global_state(SDL2::SDL2)
add_executable(pal4-windows-vulkan EXCLUDE_FROM_ALL)
pal4_add_sdl_vulkan_player(pal4-windows-vulkan)
target_sources(pal4-windows-vulkan PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../../app/sdl/landscape_review.cpp")
target_sources(pal4-windows-vulkan PRIVATE "${CMAKE_CURRENT_LIST_DIR}/player_host.cpp" "${CMAKE_CURRENT_LIST_DIR}/feedback_upload.cpp")
set(_repo "${CMAKE_CURRENT_LIST_DIR}/../../..")
set(_launcher "${_repo}/launcher")
include("${_launcher}/build_info.cmake")
pal4_launcher_build_info(pal4-windows-vulkan)
target_sources(pal4-windows-vulkan PRIVATE
    "${_launcher}/ports/windows/launcher.cpp" "${_launcher}/ports/windows/jobs.cpp"
    "${_launcher}/ports/windows/crash.cpp" "${_launcher}/ports/windows/paint.cpp"
    "${_launcher}/core/update/update_manifest.cpp" "${_launcher}/core/import/data_import.cpp")
target_include_directories(pal4-windows-vulkan PRIVATE "${_repo}" "${_repo}/game")
target_link_libraries(pal4-windows-vulkan PRIVATE gdiplus comctl32 uuid)
set(PAL4_WINDOWS_UPDATE_REPOSITORY "betesla/OpenPAL4" CACHE STRING "Gitee owner/repository for Windows updates")
# Keep explicit -D overrides, but don't pin a file-derived version in CMakeCache.
if(NOT DEFINED PAL4_LAUNCHER_VERSION)
    pal4_read_port_version(windows PAL4_LAUNCHER_VERSION)
endif()
target_compile_definitions(pal4-windows-vulkan PRIVATE PAL4_WINDOWS_UPDATE_REPOSITORY="${PAL4_WINDOWS_UPDATE_REPOSITORY}" PAL4_LAUNCHER_VERSION="${PAL4_LAUNCHER_VERSION}")
target_compile_definitions(pal4-windows-vulkan PRIVATE PAL4_TEST_VERSION="windows-vulkan-experimental")
target_include_directories(pal4-windows-vulkan PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}" "${PAL4_SDL_MIXER_INCLUDE}" "${PAL4_MPV_INCLUDE}")
target_link_libraries(pal4-windows-vulkan PRIVATE "${PAL4_SDL_MIXER_LIBRARY}" "${PAL4_MPV_LIBRARY}" winhttp bcrypt advapi32 shell32 ole32 comdlg32)
add_dependencies(pal4-windows-vulkan pal4-vulkan-atomic-shaders)
get_target_property(shader_dir pal4-vulkan-atomic-shaders BINARY_DIR)
if(PAL4_VULKAN_MATERIAL_STUDY)
    target_sources(pal4-windows-vulkan PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/../../app/sdl/material_world.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/../../app/sdl/material_review.cpp")
    target_compile_definitions(pal4-windows-vulkan PRIVATE PAL4_VULKAN_MATERIAL_STUDY)
    add_dependencies(pal4-windows-vulkan pal4-vulkan-study-shader)
    set_property(TARGET pal4-windows-vulkan APPEND PROPERTY LINK_DEPENDS "${shader_dir}/material_study.frag.spv")
    add_custom_command(TARGET pal4-windows-vulkan POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${shader_dir}/material_study.frag.spv" "$<TARGET_FILE_DIR:pal4-windows-vulkan>")
endif()
add_custom_command(TARGET pal4-windows-vulkan POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${shader_dir}/atomic_basic.vert.spv" "$<TARGET_FILE_DIR:pal4-windows-vulkan>"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${shader_dir}/atomic_basic.frag.spv" "$<TARGET_FILE_DIR:pal4-windows-vulkan>"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${shader_dir}/combat_oldtv.frag.spv" "$<TARGET_FILE_DIR:pal4-windows-vulkan>"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${shader_dir}/scene_invert.frag.spv" "$<TARGET_FILE_DIR:pal4-windows-vulkan>"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${shader_dir}/scene_blur.frag.spv" "$<TARGET_FILE_DIR:pal4-windows-vulkan>"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:SDL2::SDL2>" "$<TARGET_FILE_DIR:pal4-windows-vulkan>"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PAL4_SDL_MIXER_DLL}" "$<TARGET_FILE_DIR:pal4-windows-vulkan>"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PAL4_MPV_DLL}" "$<TARGET_FILE_DIR:pal4-windows-vulkan>")
# The official VC package keeps the dynamically loaded tracker decoder
# separate from SDL2_mixer.dll; deploy it with its matching license.
get_filename_component(PAL4_SDL_MIXER_DLL_DIR "${PAL4_SDL_MIXER_DLL}" DIRECTORY)
foreach(PAL4_SDL_MIXER_OPTIONAL_FILE IN ITEMS
    "${PAL4_SDL_MIXER_DLL_DIR}/optional/libxmp.dll"
    "${PAL4_SDL_MIXER_DLL_DIR}/optional/LICENSE.xmp.txt")
    if(NOT EXISTS "${PAL4_SDL_MIXER_OPTIONAL_FILE}")
        message(FATAL_ERROR "SDL2_mixer tracker runtime prerequisite missing: ${PAL4_SDL_MIXER_OPTIONAL_FILE}")
    endif()
    set_property(TARGET pal4-windows-vulkan APPEND PROPERTY LINK_DEPENDS "${PAL4_SDL_MIXER_OPTIONAL_FILE}")
    add_custom_command(TARGET pal4-windows-vulkan POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PAL4_SDL_MIXER_OPTIONAL_FILE}" "$<TARGET_FILE_DIR:pal4-windows-vulkan>")
endforeach()
if(MSVC)
    target_compile_options(pal4-windows-vulkan PRIVATE /utf-8)
endif()
if(BUILD_TESTING)
    add_executable(pal4_windows_launcher_contract EXCLUDE_FROM_ALL
        "${_launcher}/ports/windows/tests/windows_launcher_tests.cpp" "${_launcher}/ports/windows/crash.cpp")
    target_include_directories(pal4_windows_launcher_contract PRIVATE "${_repo}" "${_repo}/game")
    target_link_libraries(pal4_windows_launcher_contract PRIVATE winhttp bcrypt shell32 advapi32)
    target_compile_options(pal4_windows_launcher_contract PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    target_compile_features(pal4_windows_launcher_contract PRIVATE cxx_std_20)
    add_test(NAME pal4_windows_launcher_contract COMMAND pal4_windows_launcher_contract)
    add_executable(pal4_vk_player_options_tests EXCLUDE_FROM_ALL
        ../../tests/vulkan/player_options_tests.cpp ../../app/sdl/vulkan_player_options.cpp)
    target_link_libraries(pal4_vk_player_options_tests PRIVATE
        pal4_sdl_global_state pal4_vulkan_player_platform)
    if(MSVC)
        target_compile_options(pal4_vk_player_options_tests PRIVATE /utf-8)
    endif()
    add_test(NAME pal4_vk_player_options COMMAND pal4_vk_player_options_tests)
endif()
