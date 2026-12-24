if(NOT CMAKE_SYSTEM_PROCESSOR STREQUAL "aarch64" OR NOT EXISTS "${NVK_ARCHIVE}" OR
   NOT EXISTS "${VULKAN_HEADERS}/vulkan/vulkan.h")
    message(FATAL_ERROR "Use Switch.cmake and set NVK_ARCHIVE and VULKAN_HEADERS")
endif()
set(PAL4_OPENAL_LOOPBACK_ONLY ON)
set(HAVE_LIBATOMIC OFF CACHE INTERNAL "Switch has no separate libatomic" FORCE)
set(ALSOFT_DLOPEN OFF CACHE BOOL "Use static Switch audio" FORCE)
set(ENV{PKG_CONFIG_LIBDIR} "${DEVKITPRO}/portlibs/switch/lib/pkgconfig")
set(PKG_CONFIG_EXECUTABLE "${DEVKITPRO}/portlibs/switch/bin/aarch64-none-elf-pkg-config" CACHE FILEPATH "Switch pkg-config")
find_package(PkgConfig REQUIRED)
pkg_check_modules(SWITCH_SDL REQUIRED sdl2 SDL2_mixer mpv)
add_library(pal4_switch_sdl INTERFACE)
add_library(SDL2::SDL2 ALIAS pal4_switch_sdl)
target_include_directories(pal4_switch_sdl SYSTEM INTERFACE ${SWITCH_SDL_STATIC_INCLUDE_DIRS}
    "${DEVKITPRO}/libnx/include" "${DEVKITPRO}/portlibs/switch/include")
target_link_directories(pal4_switch_sdl INTERFACE ${SWITCH_SDL_STATIC_LIBRARY_DIRS} "${DEVKITPRO}/libnx/lib")
# libass in mpv references FreeType after RmlUi has already linked it.
# Keep the same pinned archive in the rescan group, rather than allowing
# CMake to move the pkg-config "freetype" target ahead of libass.
list(REMOVE_ITEM SWITCH_SDL_STATIC_LIBRARIES freetype)
target_link_libraries(pal4_switch_sdl INTERFACE "-Wl,--start-group" ${SWITCH_SDL_STATIC_LIBRARIES}
    "$<TARGET_FILE:freetype>" nx pthread m "-Wl,--end-group")
find_program(PAL4_GLSLANG glslangValidator REQUIRED)
set(pal4_shader_compiler "${PAL4_GLSLANG}" -V --target-env vulkan1.2)
set(pal4_shader_include -x)
include(../../app/sdl/global_state.cmake)
include(../../app/sdl/vulkan_player.cmake)
include("${CMAKE_CURRENT_LIST_DIR}/../../../launcher/build_info.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/../../../tools/portable/switch_capture.cmake")

function(pal4_add_switch_vulkan_game)
    pal4_add_sdl_global_state(SDL2::SDL2)
    target_sources(pal4_chapter_combat_audio PRIVATE ../../media/audio/openal_mixer_bridge.cpp)
    target_compile_definitions(pal4_chapter_combat_audio PRIVATE PAL4_COMBAT_SDL_MIXER_LOOPBACK=1)
    target_link_libraries(pal4_chapter_combat_audio PRIVATE SDL2::SDL2)
    target_compile_options(OpenAL PRIVATE -ftls-model=local-exec)
    add_executable(pal4_switch_vulkan_game)
    pal4_launcher_build_info(pal4_switch_vulkan_game)
    pal4_add_sdl_vulkan_player(pal4_switch_vulkan_game)
    set(root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../..")
    target_include_directories(pal4_switch_vulkan_game PRIVATE "${root}" "${root}/game")
    target_sources(pal4_switch_vulkan_game PRIVATE
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/vulkan_player_host.cpp"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/error_recovery.cpp"
        "${root}/launcher/ports/switch/launcher.cpp"
        "${root}/launcher/ports/switch/switch_update.cpp"
        "${root}/launcher/ports/switch/switch_data_import.cpp"
        "${root}/launcher/core/update/update_manifest.cpp"
        "${root}/launcher/core/import/data_import.cpp"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/feedback_upload.cpp"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/vulkan_title_settings_platform.cpp")
    target_link_libraries(pal4_switch_vulkan_game PRIVATE curl z nx Freetype::Freetype)
    set_target_properties(pal4_switch_vulkan_game PROPERTIES SUFFIX ".elf")
    pal4_read_port_version(switch switch_game_version)
    string(LENGTH "${switch_game_version}" version_length)
    if(version_length GREATER 15)
        message(FATAL_ERROR "Switch port version does not fit the NACP display version")
    endif()
    set(PAL4_SWITCH_UPDATE_REPO "betesla/OpenPAL4" CACHE STRING "Gitee owner/repo for Switch update releases")
    if(PAL4_SWITCH_UPDATE_REPO AND NOT PAL4_SWITCH_UPDATE_REPO MATCHES "^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$")
        message(FATAL_ERROR "PAL4_SWITCH_UPDATE_REPO must be a Gitee owner/repo slug")
    endif()
    target_compile_definitions(pal4_switch_vulkan_game PRIVATE PAL4_TEST_VERSION="switch-vulkan"
        PAL4_FEEDBACK_VERSION="${switch_game_version}"
        PAL4_SWITCH_VERSION="${switch_game_version}"
        PAL4_SWITCH_UPDATE_REPO="${PAL4_SWITCH_UPDATE_REPO}")
    get_target_property(shader_dir pal4-vulkan-atomic-shaders BINARY_DIR)
    set(shader_files
        "${shader_dir}/atomic_basic.vert.spv"
        "${shader_dir}/atomic_basic.frag.spv"
        "${shader_dir}/combat_oldtv.frag.spv"
        "${shader_dir}/scene_invert.frag.spv"
        "${shader_dir}/scene_blur.frag.spv")
    set_target_properties(pal4_switch_vulkan_game PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${shader_dir}")
    set(romfs "${shader_dir}/romfs")
    set(tls_roots
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/certs/TrustAsia_TLS_RSA_Root_CA.pem"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/certs/ISRG_Root_X2.pem")
    set(nacp "${shader_dir}/pal4_vulkan.nacp")
    set(nro "${shader_dir}/pal4_vulkan.nro")
    pal4_create_capture_nacp("${nacp}" "PAL4 Vulkan" "OpenPAL4" "${switch_game_version}")
    add_custom_command(OUTPUT "${nro}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${romfs}/shaders"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${romfs}/certs"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${tls_roots} "${romfs}/certs"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            ${shader_files} "${romfs}/shaders"
        COMMAND "${DEVKITPRO}/tools/bin/elf2nro" "$<TARGET_FILE:pal4_switch_vulkan_game>" "${nro}"
            "--nacp=${nacp}" "--romfsdir=${romfs}"
        DEPENDS pal4_switch_vulkan_game "${nacp}" ${shader_files} ${tls_roots}
        VERBATIM)
    add_custom_target(pal4_switch_vulkan_nro DEPENDS "${nro}")

    # Existing HOME icons request this legacy filename, not the game's NRO.
    # Send both paths to one updatable launcher without embedding a second copy.
    add_executable(pal4_switch_home_entry "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/home_entry.cpp")
    target_include_directories(pal4_switch_home_entry PRIVATE "${root}")
    target_compile_features(pal4_switch_home_entry PRIVATE cxx_std_20)
    target_link_libraries(pal4_switch_home_entry PRIVATE nx)
    set_target_properties(pal4_switch_home_entry PROPERTIES SUFFIX ".elf")
    set(home_nacp "${shader_dir}/pal4_dev_launcher.nacp")
    set(home_nro "${shader_dir}/pal4_dev_launcher.nro")
    pal4_create_capture_nacp("${home_nacp}" "OpenPAL4 HOME" "OpenPAL4" "${switch_game_version}")
    add_custom_command(OUTPUT "${home_nro}"
        COMMAND "${DEVKITPRO}/tools/bin/elf2nro" "$<TARGET_FILE:pal4_switch_home_entry>" "${home_nro}"
            "--nacp=${home_nacp}"
        DEPENDS pal4_switch_home_entry "${home_nacp}"
        VERBATIM)
    add_custom_target(pal4_switch_home_nro DEPENDS "${home_nro}")
    add_dependencies(pal4_switch_vulkan_nro pal4_switch_home_nro)
endfunction()
