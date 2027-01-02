cmake_minimum_required(VERSION 3.22)
project(pal4_portable LANGUAGES CXX)
include(cmake/SaveArchive.cmake)
include("${CMAKE_CURRENT_LIST_DIR}/../../launcher/contracts.cmake")
include(cmake/IntroductionPage.cmake)
include(cmake/QuantitySpinner.cmake)
option(PAL4_MODERN_GAMEPAD "Camera-relative analog controls; OFF preserves original input dispatch" OFF)
option(PAL4_LIBRW_REUSE_SCENE_OPTIONS "Reuse immutable per-layer scene options (validated opt-in candidate)" OFF)
option(PAL4_LIBRW_EFFECT_VALIDATED_COLOR_FASTPATH "Convert already validated RGBA8 vertices without repeating validation" OFF)
option(PAL4_LIBRW_WORLD_ACTOR_SECTOR_INDEX "Limit changed-actor tie removal to tracked sectors (opt-in candidate)" OFF)
include(cmake/RenderWareMath.cmake)
include(cmake/RenderWareCollision.cmake)
add_library(pal4_base_object_weapon STATIC objects/base_object_weapon.cpp)
target_include_directories(pal4_base_object_weapon PUBLIC ..)
target_compile_features(pal4_base_object_weapon PUBLIC cxx_std_20)
set_target_properties(pal4_base_object_weapon PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    # 源码和中文注释统一UTF-8，不依赖本机构建缓存中的CXX_FLAGS。
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/utf-8>")
endif()

enable_language(C)
if(MSVC)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
endif()
set(PAL4_LIBRW_PLATFORM "NULL" CACHE STRING "librw backend; VULKAN requires a Windows host adapter")
set_property(CACHE PAL4_LIBRW_PLATFORM PROPERTY STRINGS NULL GL3 VULKAN)
option(PAL4_LIBRW_GL3_VAOS "Enable librw GL3 vertex arrays for performance A/B profiling" OFF)
option(PAL4_LIBRW_UNIFORM_CACHE "Skip unchanged PAL4 GL3 material uniform uploads" ON)
if(NOT PAL4_LIBRW_PLATFORM MATCHES "^(NULL|GL3|VULKAN)$")
    message(FATAL_ERROR "PAL4 portable runtime supports NULL, GL3 and VULKAN")
endif()
if(PAL4_LIBRW_GL3_VAOS AND NOT PAL4_LIBRW_PLATFORM STREQUAL "GL3")
    message(FATAL_ERROR "PAL4_LIBRW_GL3_VAOS requires PAL4_LIBRW_PLATFORM=GL3")
endif()
set(LIBRW_PLATFORM "${PAL4_LIBRW_PLATFORM}" CACHE STRING "Selected PAL4 librw backend" FORCE)
set(LIBRW_TOOLS OFF CACHE BOOL "" FORCE)
set(LIBRW_EXAMPLES OFF CACHE BOOL "" FORCE)
set(LIBRW_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(../third_party/librw librw)
set_target_properties(librw PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(PAL4_LIBRW_GL3_VAOS)
    # InstanceDataHeader layout changes under this feature macro. Propagate it
    # to librw and every consumer of rwgl3.h through librw's usage interface.
    target_compile_definitions(librw PUBLIC "$<$<COMPILE_LANGUAGE:CXX>:RW_GL_USE_VAOS>")
endif()
target_compile_definitions(librw PRIVATE LIBRW_PAL4_ROTATION_ROUNDING LIBRW_PAL4_FRUSTUM_ROUNDING LIBRW_PAL4_FRAME_FLAGS LIBRW_PAL4_HANIM_SLERP LIBRW_PAL4_INVERSE_ROUNDING)
target_link_libraries(librw PRIVATE pal4_rw_scalar_compat)
target_compile_options(librw PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-ffp-contract=off>
    $<$<CXX_COMPILER_ID:MSVC>:/fp:strict>)
target_link_libraries(pal4_rw_math_compat PRIVATE librw)
target_include_directories(pal4_rw_math_compat PRIVATE ../third_party/librw/src)
# PAL4 owns CPK/image decoding and supplies decoded images in memory.
# Keep upstream's incompatible private PNG codec out of the link.
target_compile_definitions(librw PRIVATE LIBRW_NO_IMAGE_FILE_FORMATS)
get_target_property(_pal4_rw_sources librw SOURCES)
list(FILTER _pal4_rw_sources EXCLUDE REGEX "(^|[/\\\\])(png\\.cpp|lodepng[/\\\\]lodepng\\.cpp)$")
set_property(TARGET librw PROPERTY SOURCES "${_pal4_rw_sources}")
add_library(pal4_geometry_queue_order STATIC effects/geometry_queue_order.cpp effects/geometry_alpha.cpp effects/scene_render_queue.cpp compat/rw_geometry_plugin.cpp)
target_include_directories(pal4_geometry_queue_order PUBLIC .. PRIVATE ..)
target_compile_features(pal4_geometry_queue_order PUBLIC cxx_std_20)
target_compile_options(pal4_geometry_queue_order PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall;-Wextra;-Werror;-ffp-contract=off>
    $<$<CXX_COMPILER_ID:MSVC>:/fp:strict>)
set_target_properties(pal4_geometry_queue_order PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(PAL4_LIBRW_PLATFORM MATCHES "^(GL3|VULKAN)$")
    add_library(pal4_librw_texture STATIC ../render/librw/texture_resource.cpp)
    add_library(pal4_librw_geometry_alpha STATIC ../render/librw/geometry_alpha.cpp)
    target_include_directories(pal4_librw_geometry_alpha PUBLIC ..)
    target_include_directories(pal4_librw_geometry_alpha SYSTEM PRIVATE ../third_party/librw)
    target_link_libraries(pal4_librw_geometry_alpha PRIVATE librw pal4_geometry_queue_order)
    target_compile_features(pal4_librw_geometry_alpha PUBLIC cxx_std_20)
    target_compile_options(pal4_librw_geometry_alpha PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall;-Wextra;-Werror;-ffp-contract=off>)
    set_target_properties(pal4_librw_geometry_alpha PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_include_directories(pal4_librw_texture PUBLIC ..)
    target_include_directories(pal4_librw_texture SYSTEM PRIVATE ../third_party/librw)
    target_link_libraries(pal4_librw_texture PRIVATE librw pal4_dds_codec)
    target_compile_features(pal4_librw_texture PUBLIC cxx_std_20)
    target_compile_options(pal4_librw_texture PRIVATE
        $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Werror;-ffp-contract=off>)
    set_target_properties(pal4_librw_texture PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(pal4_librw_actor STATIC ../render/librw/actor_renderer.cpp ../render/librw/native_actor_resource.cpp ../render/librw/shadow_light.cpp
        ../render/librw/atomic_frustum.cpp compat/rw_plugin_8452.cpp characters/actor_animation_binding.cpp)
    target_include_directories(pal4_librw_actor PUBLIC .. PRIVATE ..)
    target_include_directories(pal4_librw_actor SYSTEM PRIVATE ../third_party/librw)
    target_sources(pal4_librw_actor PRIVATE ../render/librw/actor_bounds.cpp)
    target_link_libraries(pal4_librw_actor PRIVATE pal4_base_object_weapon pal4_portable_actor pal4_portable_world librw pal4_librw_texture pal4_portable_shadow_resource_policy pal4_librw_geometry_alpha pal4_geometry_queue_order pal4_rw_math_compat)
    target_compile_features(pal4_librw_actor PUBLIC cxx_std_20)
    target_compile_options(pal4_librw_actor PRIVATE
        $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Werror;-ffp-contract=off>)
    set_target_properties(pal4_librw_actor PROPERTIES POSITION_INDEPENDENT_CODE ON)
endif()

if(PAL4_LIBRW_PLATFORM STREQUAL "VULKAN")
    add_library(pal4_librw_shadow_camera STATIC
        ../render/librw/shadow_camera.cpp ../render/librw/camera_runtime_state.cpp)
    target_compile_features(pal4_librw_shadow_camera PUBLIC cxx_std_20)
    target_include_directories(pal4_librw_shadow_camera PUBLIC .. PRIVATE ..)
    target_link_libraries(pal4_librw_shadow_camera PRIVATE librw pal4_portable_camera_game pal4_rw_math_compat)
endif()

if(PAL4_LIBRW_PLATFORM STREQUAL "GL3")
    target_sources(pal4_librw_texture PRIVATE ../render/librw/compressed_texture.cpp)
    add_library(pal4_librw_scene STATIC ../render/librw/scene_renderer.cpp ../render/librw/pal4_pipeline.cpp
        ../render/librw/effect_renderer.cpp ../render/librw/native_scene_resource.cpp ../render/librw/sector_tree.cpp)
    target_compile_definitions(pal4_librw_scene PRIVATE
        PAL4_LIBRW_UNIFORM_CACHE=$<BOOL:${PAL4_LIBRW_UNIFORM_CACHE}>
        PAL4_REUSE_SCENE_OPTIONS=$<BOOL:${PAL4_LIBRW_REUSE_SCENE_OPTIONS}>
        PAL4_EFFECT_VALIDATED_COLOR_FASTPATH=$<BOOL:${PAL4_LIBRW_EFFECT_VALIDATED_COLOR_FASTPATH}>
        PAL4_WORLD_ACTOR_SECTOR_INDEX=$<BOOL:${PAL4_LIBRW_WORLD_ACTOR_SECTOR_INDEX}>)
    target_include_directories(pal4_librw_scene PUBLIC ..)
    target_include_directories(pal4_librw_scene SYSTEM PRIVATE ../third_party/librw)
    target_link_libraries(pal4_librw_scene PRIVATE librw pal4_librw_texture pal4_geometry_queue_order pal4_rw_math_compat pal4_librw_geometry_alpha pal4_portable_uv_animation)
    target_compile_features(pal4_librw_scene PUBLIC cxx_std_20)
    target_compile_options(pal4_librw_scene PRIVATE
        $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Werror;-ffp-contract=off>)
    set_target_properties(pal4_librw_scene PROPERTIES POSITION_INDEPENDENT_CODE ON)
    if(CMAKE_SYSTEM_NAME STREQUAL "NintendoSwitch" OR CMAKE_CXX_FLAGS MATCHES "__SWITCH__")
        # Pal4Pipeline's render callback uses TLS independently of the profiler.
        # libnx static executables require local-exec even for PIC archives.
        target_compile_options(pal4_librw_scene PRIVATE -ftls-model=local-exec)
    endif()
    target_link_libraries(pal4_librw_scene PRIVATE pal4_librw_actor)
    target_link_libraries(pal4_librw_scene PRIVATE pal4_rw_box_compat)
    add_library(pal4_librw_device STATIC ../render/librw/device.cpp ../render/librw/camera_runtime_state.cpp ../render/librw/texture_pass.cpp ../render/librw/texture_pixels.cpp ../render/librw/shadow_mask_pass.cpp ../render/librw/shadow_camera.cpp
        scene/camera_texture_pass.cpp scene/camera_scene_frame.cpp)
    target_sources(pal4_librw_device PRIVATE ../render/librw/oldtv_pass.cpp)
    target_sources(pal4_librw_device PRIVATE ../render/librw/camera_frame_snapshot.cpp
        ../render/librw/effect_camera_object_host.cpp)
    target_include_directories(pal4_librw_device PUBLIC .. PRIVATE ..)
    target_include_directories(pal4_librw_device SYSTEM PUBLIC ../third_party/librw)
    target_link_libraries(pal4_librw_device PUBLIC librw)
    target_link_libraries(pal4_librw_device PRIVATE pal4_portable_camera_game pal4_rw_math_compat)
    target_compile_features(pal4_librw_device PUBLIC cxx_std_20)
    target_compile_options(pal4_librw_device PRIVATE
        $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Werror;-ffp-contract=off>)
    set_target_properties(pal4_librw_device PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(pal4_librw_backend STATIC ../render/librw/backend.cpp ../render/librw/frame_runtime_state.cpp)
    target_include_directories(pal4_librw_backend PUBLIC ..)
    target_link_libraries(pal4_librw_backend PUBLIC pal4_librw_device
        PRIVATE pal4_librw_scene pal4_librw_actor pal4_portable_actor_shadow_mask)
    target_compile_features(pal4_librw_backend PUBLIC cxx_std_20)
    target_compile_options(pal4_librw_backend PRIVATE
        $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Werror;-ffp-contract=off>)
    set_target_properties(pal4_librw_backend PROPERTIES POSITION_INDEPENDENT_CODE ON)
    if(LIBRW_GL3_GFXLIB STREQUAL "SDL2")
        add_library(pal4_librw_sdl_device STATIC ../render/librw/sdl_device.cpp)
        target_include_directories(pal4_librw_sdl_device PUBLIC ..)
        target_link_libraries(pal4_librw_sdl_device PUBLIC pal4_librw_device)
        target_compile_features(pal4_librw_sdl_device PUBLIC cxx_std_20)
        target_compile_options(pal4_librw_sdl_device PRIVATE
            $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Werror;-ffp-contract=off>)
        set_target_properties(pal4_librw_sdl_device PROPERTIES POSITION_INDEPENDENT_CODE ON)
        target_sources(pal4_librw_backend PRIVATE ../render/librw/sdl_backend.cpp)
        target_link_libraries(pal4_librw_backend PUBLIC pal4_librw_sdl_device)
    elseif(LIBRW_GL3_GFXLIB STREQUAL "HOST")
        target_sources(pal4_librw_backend PRIVATE ../render/librw/host_backend.cpp)
    endif()
endif()
add_library(pal4_gameplay_crt_random STATIC session/gameplay_crt_random.cpp)
target_include_directories(pal4_gameplay_crt_random PUBLIC .. PRIVATE ..)
target_compile_features(pal4_gameplay_crt_random PUBLIC cxx_std_20)
set_target_properties(pal4_gameplay_crt_random PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_portable_profile STATIC base/frame_profile.cpp base/async_diagnostics.cpp)
target_include_directories(pal4_portable_profile PUBLIC ..)
target_compile_features(pal4_portable_profile PUBLIC cxx_std_20)
if(CMAKE_SYSTEM_NAME STREQUAL "NintendoSwitch" OR CMAKE_CXX_FLAGS MATCHES "__SWITCH__")
    # The inline profiler accesses TLS in every consumer, including PIC static
    # libraries. libnx requires local-exec; make it a transitive requirement.
    target_compile_options(pal4_portable_profile PUBLIC -ftls-model=local-exec)
endif()
find_package(Threads REQUIRED)
target_link_libraries(pal4_portable_profile PUBLIC Threads::Threads)
set_target_properties(pal4_portable_profile PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(TARGET pal4_librw_scene)
    target_link_libraries(pal4_librw_scene PRIVATE pal4_portable_profile)
endif()
if(ANDROID OR UNIX OR CMAKE_SYSTEM_NAME STREQUAL "NintendoSwitch" OR CMAKE_CXX_FLAGS MATCHES "__SWITCH__")
    add_library(pal4_profile_server STATIC base/profile_server.cpp)
    target_link_libraries(pal4_profile_server PUBLIC pal4_portable_profile)
    set_target_properties(pal4_profile_server PROPERTIES POSITION_INDEPENDENT_CODE ON)
endif()
add_library(pal4_portable_uv_schema_game STATIC compat/rw_dict_schema.cpp scene/game_world_renderer.cpp)
target_include_directories(pal4_portable_uv_schema_game PUBLIC ..)
target_compile_features(pal4_portable_uv_schema_game PUBLIC cxx_std_20)
set_target_properties(pal4_portable_uv_schema_game PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_portable_resource_frame_policy STATIC
    resources/game_resource_manager_update.cpp resources/game_resource_manager_render.cpp
    resources/game_resource_manager_runtime_stub.cpp)
target_include_directories(pal4_portable_resource_frame_policy PUBLIC ..)
target_link_libraries(pal4_portable_resource_frame_policy PRIVATE pal4_portable_uv_schema_game)
target_compile_features(pal4_portable_resource_frame_policy PUBLIC cxx_std_20)
target_compile_options(pal4_portable_resource_frame_policy PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall;-Wextra;-Werror;-ffp-contract=off>
    $<$<CXX_COMPILER_ID:MSVC>:/W4;/WX;/fp:strict>)
set_target_properties(pal4_portable_resource_frame_policy PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_portable_uv_animation STATIC effects/uv_animation.cpp effects/uv_material_list.cpp)
target_include_directories(pal4_portable_uv_animation PUBLIC ..)
target_compile_features(pal4_portable_uv_animation PUBLIC cxx_std_20)
target_link_libraries(pal4_portable_uv_animation PRIVATE librw pal4_portable_uv_schema_game)
set_target_properties(pal4_portable_uv_animation PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_executable(pal4-uv-animation-tests EXCLUDE_FROM_ALL ../tests/graphics/uv_animation_tests.cpp)
target_link_libraries(pal4-uv-animation-tests PRIVATE pal4_portable_uv_animation)
add_executable(pal4-world-uv-dispatch-tests EXCLUDE_FROM_ALL ../tests/scene/game_world_renderer_tests.cpp)
target_link_libraries(pal4-world-uv-dispatch-tests PRIVATE pal4_portable_uv_schema_game)
add_executable(pal4-dff-winding-tests EXCLUDE_FROM_ALL ../tests/core/dff_environment_winding_tests.cpp)
target_link_libraries(pal4-dff-winding-tests PRIVATE pal4_portable_actor)
target_link_libraries(pal4-dff-winding-tests PRIVATE pal4_portable_world)
add_library(pal4_ui_xml STATIC ../third_party/tinyxml-2.5.3/tinyxml.cpp
    ../third_party/tinyxml-2.5.3/tinyxmlparser.cpp ../third_party/tinyxml-2.5.3/tinyxmlerror.cpp)
target_include_directories(pal4_ui_xml SYSTEM PUBLIC ../third_party/tinyxml-2.5.3)
target_compile_definitions(pal4_ui_xml PUBLIC TIXML_USE_STL)
set_target_properties(pal4_ui_xml PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_portable_saves STATIC saves/save_catalog.cpp saves/game_data_save.cpp
    session/game_data_bitset_codec.cpp
    saves/game_save_reader.cpp saves/game_save_writer.cpp)
target_link_libraries(pal4_portable_saves PUBLIC pal4_save_archive)
target_include_directories(pal4_portable_saves PUBLIC ..)
set_target_properties(pal4_portable_saves PROPERTIES POSITION_INDEPENDENT_CODE ON)
foreach(_archive_target IN ITEMS pal4_archive_stream pal4_binary_xml pal4_save_archive pal4_portable_saves)
    if(MSVC)
        target_compile_options(${_archive_target} PRIVATE /W4 /WX)
    else()
        target_compile_options(${_archive_target} PRIVATE -Wall -Wextra -Werror)
    endif()
endforeach()
add_library(pal4_package_lzo STATIC ../third_party/minilzo-2.09/minilzo.c)
target_include_directories(pal4_package_lzo PUBLIC ../third_party/minilzo-2.09)
set_target_properties(pal4_package_lzo PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_portable_package STATIC resources/package.cpp resources/package_archive.cpp
    resources/package_archive_index.cpp resources/package_name_crc.cpp resources/package_tea.cpp)
target_include_directories(pal4_portable_package PUBLIC .. ..)
target_compile_features(pal4_portable_package PUBLIC cxx_std_20)
set_target_properties(pal4_portable_package PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_portable_package PRIVATE pal4_package_lzo)
add_library(pal4_portable_ui_resources STATIC ../ui/game/ui_resources.cpp)
target_include_directories(pal4_portable_ui_resources PUBLIC ..)
target_compile_features(pal4_portable_ui_resources PUBLIC cxx_std_20)
target_link_libraries(pal4_portable_ui_resources PRIVATE pal4_portable_package)
set_target_properties(pal4_portable_ui_resources PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_portable_csb STATIC scripting/csb.cpp scripting/csb_execution.cpp base/gbk.cpp)
target_include_directories(pal4_portable_csb PRIVATE ../third_party/unicode-cp936)
target_include_directories(pal4_portable_csb PUBLIC ..)
target_compile_features(pal4_portable_csb PUBLIC cxx_std_20)
set_target_properties(pal4_portable_csb PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_portable_original_database STATIC resources/original_database.cpp)
target_sources(pal4_portable_original_database PRIVATE ../ui/game/mission_catalog.cpp
    session/game_data_mission_assignment.cpp session/game_data_mission_selection.cpp)
target_include_directories(pal4_portable_original_database PUBLIC .. ..)
target_compile_features(pal4_portable_original_database PUBLIC cxx_std_20)
target_link_libraries(pal4_portable_original_database PUBLIC
    pal4_portable_package pal4_portable_csb)
set_target_properties(pal4_portable_original_database PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_portable_scene STATIC scene/scene.cpp scene/camera.cpp)
add_library(pal4_portable_battle STATIC combat/battle_state.cpp)
target_include_directories(pal4_portable_battle PUBLIC .. ..)
target_compile_features(pal4_portable_battle PUBLIC cxx_std_20)
set_target_properties(pal4_portable_battle PROPERTIES POSITION_INDEPENDENT_CODE ON)
# Shared request ownership is needed by both Scene handoff and Combat Entry.
# Keep it below either state owner to avoid a Combat -> arena dependency.
add_library(pal4_portable_combat_request STATIC
    combat/runtime.cpp combat/request_config.cpp
    combat/scripts.cpp
    scripting/native_script_combat_config.cpp
    scripting/script_combat_config.cpp scripting/script_combat_vip_monster.cpp
    scripting/script_combat_start.cpp scripting/script_command_queue.cpp
    combat/combat_monster_creation.cpp)
target_include_directories(pal4_portable_combat_request PUBLIC .. ..)
target_compile_features(pal4_portable_combat_request PUBLIC cxx_std_20)
target_link_libraries(pal4_portable_combat_request PUBLIC pal4_ui_xml)
set_target_properties(pal4_portable_combat_request PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_executable(pal4_chapter_combat_scripts_contract EXCLUDE_FROM_ALL ../tests/combat/scripts_tests.cpp)
target_link_libraries(pal4_chapter_combat_scripts_contract PRIVATE pal4_portable_combat_request pal4_portable_chapter_host)
add_executable(pal4_chapter_combat_configuration_binding_contract EXCLUDE_FROM_ALL
    ../tests/combat/configuration_binding_tests.cpp)
target_link_libraries(pal4_chapter_combat_configuration_binding_contract PRIVATE
    pal4_portable_combat_request pal4_portable_chapter_host)
# Shared game StringBuffer implementation is consumed by both base-object and
# singleton registration adapters. Keep one translation unit across modules.
add_library(pal4_portable_string_buffer STATIC base/string_buffer.cpp)
target_include_directories(pal4_portable_string_buffer PUBLIC ..)
target_compile_features(pal4_portable_string_buffer PUBLIC cxx_std_20)
set_target_properties(pal4_portable_string_buffer PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_portable_combat STATIC
    session/state_registry.cpp
    session/logo_state.cpp ../ui/game/logo_state.cpp
    session/pal_game_iv_state_registry.cpp session/pal_game_iv_state_transition.cpp
    combat/combat_state_lifecycle.cpp combat/combat_system_service.cpp
    combat/combat_system_cold_runtime.cpp combat/combat_runtime_owner.cpp combat/combat_formula_catalog.cpp
    combat/combat_numeric_damage_action.cpp
    combat/combat_translation_catalog.cpp combat/combat_world_resources.cpp
    combat/combat_skill_system_owner.cpp
    combat/combat_skill_execution_router.cpp
    combat/combat_normal_damage_calculator.cpp
    combat/combat_damage_action_handler.cpp combat/combat_event_property.cpp
    combat/combat_event_log_entry.cpp combat/combat_event_registry_initializer.cpp
    combat/combat_event_data_registry.cpp combat/skill_property_registry.cpp
    combat/skill_parameter_text_registry.cpp combat/skill_data_lookup.cpp
    combat/skill_event_sorter.cpp
    combat/skill_system_lifecycle.cpp combat/skill_system_event_registry.cpp
    session/singleton_manager.cpp
    combat/skill_system_dispatch.cpp scripting/script_skill_vector8.cpp
    session/game_data_database_header.cpp
    session/game_data_ai_record_sorter.cpp base/random_number_generator.cpp
    combat/combat_scene_coordinator.cpp combat/combat_scene_frame.cpp
    combat/combat_scene_update.cpp combat/combat_system_render.cpp
    combat/combat_system_update.cpp combat/combat_scene_update_owner.cpp
    combat/combat_system_session.cpp combat/combat_system_start.cpp
    combat/combat_system_start_fields.cpp combat/combat_system_start_collections.cpp
    combat/combat_system_start_console.cpp combat/combat_system_start_render.cpp
    combat/combat_system_start_ready.cpp characters/actor_manager_combat_prepare.cpp
    scene/world_state.cpp session/system_manager_aoe.cpp
    session/game_data_file_loader.cpp resources/game_db_archive_reader.cpp
    resources/game_db_archive_record_reader.cpp)
target_include_directories(pal4_portable_combat PUBLIC .. ..)
target_compile_features(pal4_portable_combat PUBLIC cxx_std_20)
target_link_libraries(pal4_portable_combat PUBLIC pal4_archive_stream pal4_portable_package
    pal4_portable_world pal4_portable_scene_data pal4_portable_original_database
    pal4_portable_combat_request pal4_portable_string_buffer)
set_target_properties(pal4_portable_combat PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_executable(pal4_combat_scene_update_owner_contract EXCLUDE_FROM_ALL ../tests/combat/combat_scene_update_owner_tests.cpp)
target_link_libraries(pal4_combat_scene_update_owner_contract PRIVATE pal4_portable_combat)
add_library(pal4_combat_console_hint_events STATIC EXCLUDE_FROM_ALL
    combat/combat_console_hint_events.cpp combat/combat_console_message_events.cpp base/game_string_reference.cpp)
target_include_directories(pal4_combat_console_hint_events PUBLIC ..)
target_compile_features(pal4_combat_console_hint_events PUBLIC cxx_std_20)
set_target_properties(pal4_combat_console_hint_events PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_chapter_game_over_state STATIC scene/game_over_state.cpp combat/combat_transition_overlay.cpp)
target_include_directories(pal4_chapter_game_over_state PUBLIC .. ..)
target_compile_features(pal4_chapter_game_over_state PUBLIC cxx_std_20)
set_target_properties(pal4_chapter_game_over_state PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_portable_game_math STATIC math/game_vector_math.cpp math/game_math_tables.cpp math/angle_conversion.cpp math/game_random_math.cpp)
target_include_directories(pal4_portable_game_math PRIVATE ..)
target_compile_features(pal4_portable_game_math PUBLIC cxx_std_20)
set_target_properties(pal4_portable_game_math PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_portable_actor STATIC characters/actor.cpp characters/original_actor.cpp characters/original_animation.cpp characters/role.cpp characters/player.cpp scene/scene_player_combat_source.cpp scripting/script_player_favor.cpp characters/player_leader.cpp characters/controller.cpp characters/controller_reset.cpp characters/player_manager_leader_transition.cpp scripting/script_skill_collection_initialize.cpp session/game_data_object_lifecycle.cpp characters/actor_manager_player_data_transfer.cpp objects/game_object_property_access.cpp session/game_manager_property_access.cpp)
target_sources(pal4_portable_actor PRIVATE characters/pal_actor_control_floor_sound.cpp
    characters/pal_actor_control_foot_effect.cpp)
target_sources(pal4_portable_actor PRIVATE characters/actor_root_events.cpp)
target_sources(pal4_portable_actor PRIVATE characters/player_scene_transition.cpp scene/game_arena_player_selection.cpp characters/pal_actor_control_actions.cpp)
target_sources(pal4_portable_actor PRIVATE characters/actor_pose_report.cpp)
target_sources(pal4_portable_actor PRIVATE session/game_data_role_record.cpp)
target_compile_definitions(pal4_portable_actor PUBLIC PAL4_MODERN_GAMEPAD=$<BOOL:${PAL4_MODERN_GAMEPAD}>)
target_sources(pal4_portable_actor PRIVATE characters/actor_control_motion.cpp)
target_sources(pal4_portable_actor PRIVATE characters/controller_free_input.cpp
    characters/actor_control_free_movement.cpp characters/actor_control_mouse_projection.cpp)
target_sources(pal4_portable_actor PRIVATE characters/controller_event_input.cpp session/direction_input.cpp session/input_manager.cpp session/input_manager_access.cpp session/input_state_record.cpp characters/actor_control_input_component.cpp
    characters/actor_control_input_events.cpp characters/actor_control_discrete_movement.cpp
    resources/game_resource_manager_transform.cpp resources/game_resource_manager_runtime_stub.cpp)
target_sources(pal4_portable_actor PRIVATE scene/game_world_material_operations.cpp
    characters/actor_playback.cpp objects/game_object_embedded_animation.cpp
    objects/game_object_animation_switch.cpp objects/game_object_animation_event_dispatcher.cpp
    objects/game_object_animation_event_loader.cpp objects/game_object_animation_event_data.cpp characters/animation_string_data.cpp)
target_sources(pal4_portable_actor PRIVATE characters/player_lock.cpp ../app/sdl/scene_ui.cpp scripting/script_entity_callbacks.cpp ../ui/game/ui_frame_manager_state_events.cpp)
target_sources(pal4_portable_actor PRIVATE characters/actor_bounds.cpp effects/atomic_position_updater.cpp effects/atomic_bounding_box_builder.cpp)
target_sources(pal4_portable_actor PRIVATE effects/atomic_distance.cpp compat/rw_plugin_8450.cpp
    scripting/script_builtin_forwarders.cpp scripting/global_data_settings.cpp)
target_link_libraries(pal4_portable_actor PRIVATE pal4_portable_game_math pal4_rw_math_compat pal4_binary_xml)
target_include_directories(pal4_portable_actor PUBLIC ..)
add_library(pal4_portable_scene_data STATIC scene/scene_data.cpp characters/monster_behavior_definition.cpp characters/monster_fuzzy_behavior_loader.cpp characters/monster_info_record_read.cpp)
target_link_libraries(pal4_portable_scene_data PRIVATE pal4_binary_xml)
target_sources(pal4_portable_scene_data PRIVATE effects/effect_document.cpp scene/gob_effect.cpp)
target_sources(pal4_portable_scene_data PRIVATE objects/game_object_npc_behavior_config.cpp scene/game_world_weather_effects.cpp)
target_sources(pal4_portable_scene_data PRIVATE effects/effect_plan.cpp effects/dialog_object_config.cpp effects/effect_system_text_manager.cpp)
target_sources(pal4_portable_scene_data PRIVATE effects/effect_tasks.cpp effects/effect_task_clock.cpp session/debug_frame_control.cpp effects/dialog_object_tasks.cpp
    tasks/gom_task_container.cpp tasks/gom_task_base.cpp effects/effect_system_task_object.cpp
    effects/pause_effect_task.cpp tasks/slow_motion_task.cpp
    tasks/showobj_task.cpp tasks/hideobj_task.cpp tasks/scale_task.cpp tasks/scale_task_config.cpp
    tasks/scale_task_animation.cpp tasks/change_color_task.cpp effects/change_color_animation.cpp)
target_compile_definitions(pal4_portable_scene_data PRIVATE PAL4_PORTABLE_RUNTIME)
target_sources(pal4_portable_scene_data PRIVATE effects/effect_geometry.cpp math/geo_cylinder.cpp)
target_sources(pal4_portable_scene_data PRIVATE effects/effect_sequence.cpp scene/clump_object_config.cpp effects/effect_system_callbacks.cpp)
target_sources(pal4_portable_scene_data PRIVATE effects/effect_transform.cpp)
target_sources(pal4_portable_scene_data PRIVATE
    tasks/track_point_array.cpp tasks/track_task.cpp tasks/track_task_animation.cpp
    tasks/track_task_config.cpp tasks/closed_track_spline.cpp)
target_sources(pal4_portable_scene_data PRIVATE effects/effect_playback.cpp effects/effect_handle.cpp
    effects/effect_system_create.cpp effects/effect_system_active_frame.cpp
    effects/effect_system_group_update.cpp effects/effect_system_cleanup.cpp)
target_sources(pal4_portable_scene_data PRIVATE scene/gob_effect_instance.cpp)
add_library(pal4_screen_effect_game STATIC scripting/script_effect_callbacks.cpp
    effects/screen_effect_script.cpp effects/screen_effect_dispatcher.cpp
    session/game_manager_render_passes.cpp session/game_manager_reset.cpp)
target_include_directories(pal4_screen_effect_game PUBLIC ..)
target_compile_features(pal4_screen_effect_game PUBLIC cxx_std_20)
set_target_properties(pal4_screen_effect_game PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_timed_effect_state STATIC tasks/timed_effect_state.cpp ../ui/game/pal_rectangle_drawer.cpp)
target_include_directories(pal4_timed_effect_state PUBLIC ..)
target_compile_features(pal4_timed_effect_state PUBLIC cxx_std_20)
set_target_properties(pal4_timed_effect_state PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_portable_scene_cg STATIC scene/scene_cg.cpp)
target_include_directories(pal4_portable_scene_cg PUBLIC .. ..)
target_compile_features(pal4_portable_scene_cg PUBLIC cxx_std_20)
target_link_libraries(pal4_portable_scene_cg PUBLIC pal4_screen_effect_game pal4_timed_effect_state)
set_target_properties(pal4_portable_scene_cg PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_sources(pal4_portable_scene_data PRIVATE scripting/script_world_effects.cpp)
target_link_libraries(pal4_portable_scene_data PUBLIC pal4_screen_effect_game)
if(TARGET pal4_librw_backend)
    target_sources(pal4_librw_backend PRIVATE ../render/librw/cg.cpp)
    target_link_libraries(pal4_librw_backend PRIVATE pal4_portable_scene_cg pal4_portable_package)
endif()
target_sources(pal4_portable_scene_data PRIVATE characters/controller_flash.cpp characters/pal_actor_control_flash_effect.cpp)
target_sources(pal4_portable_scene_data PRIVATE effects/effect_dialog.cpp
    effects/dialog_object_transform.cpp
    effects/dialog_object_playback.cpp effects/dialog_object_resume.cpp
    effects/dialog_object_start.cpp effects/dialog_object_pause.cpp
    effects/dialog_object_reset.cpp effects/dialog_object_stop.cpp
    effects/dialog_object_update.cpp effects/dialog_object_activation.cpp
    effects/dialog_object_effect_cleanup.cpp)
target_sources(pal4_portable_scene_data PRIVATE effects/effect_particle.cpp effects/particle_scene.cpp effects/particle_visual_object.cpp
    effects/hook_effect_config.cpp effects/rtk_prt_std_atomic_object.cpp effects/rtk_prt_std_atomic_configuration.cpp)
target_sources(pal4_portable_scene_data PRIVATE effects/rtk_prt_std_atomic_control.cpp
    effects/rtk_prt_std_atomic_properties.cpp effects/rtk_prt_std_atomic_task_facets.cpp
    effects/rtk_prt_std_atomic_task_slot_resolver.cpp tasks/decress_task.cpp)
# These two sources retain the original PC24 operation order and float stores.
# Protect those boundaries without changing the rest of scene_data's math.
set_property(SOURCE effects/effect_particle.cpp effects/particle_visual_object.cpp
    ../tests/graphics/effect_particle_tests.cpp
    APPEND PROPERTY COMPILE_OPTIONS
    "$<$<CXX_COMPILER_ID:MSVC>:/fp:strict>"
    "$<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-fno-fast-math;-ffp-contract=off>")

target_link_libraries(pal4_portable_scene_data PUBLIC pal4_binary_xml pal4_portable_scene pal4_portable_profile)
target_include_directories(pal4_portable_scene_data PUBLIC ..)
set_target_properties(pal4_portable_scene_data PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(pal4_portable_actor PRIVATE .. ../third_party/handmade-math)
target_link_libraries(pal4_portable_actor PUBLIC pal4_portable_scene)
target_include_directories(pal4_portable_scene PUBLIC ..)
target_compile_features(pal4_portable_scene PUBLIC cxx_std_20)
get_filename_component(PAL4_FRESH "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(AS238 "${PAL4_FRESH}/third_party/angelscript-2.38.0")
file(GLOB AS238_SOURCES CONFIGURE_DEPENDS "${AS238}/angelscript/source/*.cpp")
add_library(pal4_script_sdk STATIC ${AS238_SOURCES} "${AS238}/add_on/scriptstdstring/scriptstdstring.cpp")
target_include_directories(pal4_script_sdk SYSTEM PUBLIC "${AS238}/angelscript/include" "${AS238}/add_on/scriptstdstring")
target_compile_definitions(pal4_script_sdk PUBLIC AS_MAX_PORTABILITY)
set_target_properties(pal4_script_sdk PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_portable_sound STATIC ../media/audio/sound_asset.cpp ../media/audio/music_asset.cpp
    ../media/audio/sound_3d.cpp)
target_include_directories(pal4_portable_sound PUBLIC ..)
target_compile_features(pal4_portable_sound PUBLIC cxx_std_20)
target_link_libraries(pal4_portable_sound PRIVATE pal4_portable_package)
set_target_properties(pal4_portable_sound PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(NOT CMAKE_CROSSCOMPILING)
    add_executable(pal4_music_asset_contract EXCLUDE_FROM_ALL ../tests/media/music_asset_tests.cpp)
    target_link_libraries(pal4_music_asset_contract PRIVATE pal4_portable_sound pal4_portable_package pal4_package_lzo)
    if(BUILD_TESTING)
        add_test(NAME pal4_music_asset_contract COMMAND pal4_music_asset_contract)
        set_target_properties(pal4_music_asset_contract PROPERTIES EXCLUDE_FROM_ALL FALSE)
    endif()
endif()
add_library(pal4_audio_stream_core STATIC ../media/audio/audio_stream.cpp ../media/audio/audio_stream_update.cpp)
target_include_directories(pal4_audio_stream_core PUBLIC ..)
target_compile_features(pal4_audio_stream_core PUBLIC cxx_std_20)
set_target_properties(pal4_audio_stream_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_portable_script STATIC scripting/script.cpp scripting/script_trace.cpp scripting/script_stack.cpp scripting/script_stack_contract.cpp scripting/script_module_cache.cpp effects/screen_effect.cpp ../media/media.cpp ../media/audio/sound.cpp scripting/time_script.cpp scripting/script_sound_2d.cpp saves/settings.cpp scripting/script_pal_test_result.cpp scene/arena_services.cpp "${PAL4_FRESH}/core/scripting/script_global_variable_registry.cpp" "${PAL4_FRESH}/core/math/float_interpolator.cpp" "${PAL4_FRESH}/media/audio/background_music_player.cpp")
target_sources(pal4_portable_script PRIVATE scripting/script_round_times.cpp)
target_sources(pal4_portable_script PRIVATE characters/monster_scene_scripts.cpp)
target_sources(pal4_portable_script PRIVATE inventory/inventory.cpp inventory/inventory_services.cpp inventory/inventory_item_changes.cpp base/game_text_format.cpp scripting/script_inventory_change.cpp scripting/script_money_transaction.cpp)
target_sources(pal4_portable_script PRIVATE resources/text_catalog.cpp session/interaction_hints.cpp ../ui/game/tutorial.cpp scripting/script_tutorial_wait.cpp ../ui/game/ui_frame_manager_tutorial.cpp)
target_sources(pal4_portable_script PRIVATE ../ui/game/poetry.cpp ../ui/game/poetry_resume_dialog.cpp scripting/script_poetry_wait.cpp events/timed_event_queue.cpp)
add_executable(pal4_poetry_services_contract EXCLUDE_FROM_ALL ../tests/ui/poetry_services_tests.cpp)
target_link_libraries(pal4_poetry_services_contract PRIVATE pal4_portable_script)
target_sources(pal4_portable_script PRIVATE characters/pal_actor_control_game_event.cpp)
target_sources(pal4_portable_script PRIVATE session/system_ui.cpp scripting/script_system_ui.cpp)
target_sources(pal4_portable_script PRIVATE scripting/script_system_ui_adapter.cpp)
target_sources(pal4_portable_script PRIVATE session/game_data_state.cpp session/game_clock.cpp scripting/timed_callback_collection.cpp events/game_timer_help_window_callback.cpp inventory/inventory_subsystem.cpp)
target_sources(pal4_portable_script PRIVATE scripting/script_immediate.cpp scripting/script_builtin_handlers.cpp)
include(cmake/DialogServices.cmake)
include(cmake/MissionPage.cmake)
target_sources(pal4_portable_script PRIVATE ../ui/game/ui_sequence.cpp)
target_link_libraries(pal4_portable_script PUBLIC pal4_dialog_services)
target_sources(pal4_portable_script PRIVATE scripting/script_world_misc.cpp)
target_link_libraries(pal4_portable_script PRIVATE pal4_ui_xml PUBLIC pal4_portable_sound pal4_portable_saves pal4_gameplay_crt_random)
target_link_libraries(pal4_portable_script PRIVATE pal4_script_sdk PUBLIC pal4_portable_scene pal4_portable_csb pal4_portable_package pal4_portable_original_database)
target_include_directories(pal4_portable_script PRIVATE "${PAL4_FRESH}")
set_target_properties(pal4_portable_script PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_portable_world STATIC scene/world.cpp resources/dff_collision.cpp scene/bsp_scene.cpp scene/collision_triangle_containment.cpp)
target_sources(pal4_portable_world PRIVATE scene/game_world_collision.cpp scene/clump_collision.cpp)
target_sources(pal4_portable_world PRIVATE scene/collision_surface.cpp scene/collision_route_probe.cpp scene/floor_connectivity_probe.cpp scene/collision_tree_storage.cpp
    scene/collision_actor.cpp math/triangle_face.cpp math/line2.cpp
    math/plane3.cpp scene/height_projection.cpp scene/face_point_projection.cpp
    scene/face_path.cpp scene/face_traversal.cpp scene/face_trace_reachability.cpp
    math/collision_vector3_operations.cpp math/collision_vector2_operations.cpp)
target_sources(pal4_portable_world PRIVATE scene/scene_movement.cpp characters/pal_movement_adapter.cpp)
target_sources(pal4_portable_world PRIVATE characters/movement_secondary_helpers.cpp
    characters/pal_movement_secondary_child.cpp characters/pal_movement_secondary_collection.cpp
    characters/pal_movement_secondary_collision.cpp)
target_sources(pal4_portable_world PRIVATE objects/object_collision.cpp scene/scene_collision.cpp resources/config_composite.cpp
    resources/config_composite_collision.cpp scene/collision_segment_geometry.cpp characters/pal_movement_collision_router.cpp)
target_link_libraries(pal4_portable_world PRIVATE pal4_portable_game_math pal4_rw_math_compat pal4_rw_collision_compat pal4_rw_collision_triangle)
target_sources(pal4_portable_world PRIVATE scene/floor_attributes.cpp)
target_sources(pal4_portable_world PRIVATE objects/object_memory.cpp scene/surface_motion.cpp objects/base_object_callback_data.cpp
    objects/base_object_property_callbacks.cpp)
add_library(pal4_portable_game_camera STATIC scene/camera_system_initializer.cpp scene/camera_mode_configuration.cpp scene/camera_controller_access.cpp scene/camera_controller.cpp objects/game_camera.cpp scene/camera_data.cpp scene/camera_data_core.cpp
    scene/camera_matrix.cpp scene/camera_bounds.cpp scene/camera_frustum_geometry.cpp
    scene/camera_parameter_setters.cpp scene/camera_environment_probe.cpp scene/camera_obstacle_check.cpp)
target_sources(pal4_portable_game_camera PRIVATE scene/camera_follow.cpp scripting/script_gameplay_callbacks.cpp
    scripting/script_camera_callbacks.cpp characters/player_manager_object.cpp objects/base_object_scene_parameter.cpp
    characters/pal_actor_control_transform.cpp)
target_include_directories(pal4_portable_game_camera SYSTEM PRIVATE ../third_party/handmade-math)
target_sources(pal4_portable_game_camera PRIVATE combat/combat_camera_provider.cpp
    combat/combat_camera_access.cpp compat/rw_world_line.cpp)

target_link_libraries(pal4_portable_game_camera PRIVATE librw pal4_rw_collision_compat pal4_rw_collision_triangle)
target_compile_options(pal4_portable_game_camera PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-ffp-contract=off>)
target_link_libraries(pal4_portable_game_camera PUBLIC pal4_portable_world)
target_include_directories(pal4_portable_game_camera PRIVATE ..)
target_include_directories(pal4_portable_game_camera SYSTEM PRIVATE ../third_party/librw/src)
set_target_properties(pal4_portable_game_camera PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_portable_world PUBLIC pal4_portable_scene)
target_include_directories(pal4_portable_world PUBLIC ..)
add_library(pal4_portable_placement STATIC characters/player_placement.cpp
    scripting/script_player_position.cpp scripting/script_current_player_timed_move.cpp)
target_sources(pal4_portable_placement PRIVATE characters/player_notifications.cpp characters/player_rotation.cpp scripting/script_player_rotation.cpp)
target_sources(pal4_portable_placement PRIVATE characters/player_gob_attachment.cpp scripting/script_player_gob_attachment.cpp)
target_sources(pal4_portable_placement PRIVATE scene/arena_ready.cpp scene/game_arena_ready_handler.cpp base/uppercase_string_pair.cpp)
target_sources(pal4_portable_placement PRIVATE characters/player_turn.cpp scripting/script_player_turn.cpp)
target_sources(pal4_portable_placement PRIVATE characters/player_walk.cpp scripting/script_player_walk.cpp objects/base_object_motion.cpp)
target_sources(pal4_portable_placement PRIVATE characters/player_scene_scripts.cpp scripting/script_player_actions.cpp scripting/script_current_player_visibility.cpp scripting/script_player_garb.cpp scene/game_arena_script_scene_callbacks.cpp)
target_sources(pal4_portable_placement PRIVATE characters/player_free_movement.cpp)
target_sources(pal4_portable_placement PRIVATE session/modern_gamepad.cpp)
target_link_libraries(pal4_portable_placement PRIVATE pal4_portable_game_math pal4_portable_script)

add_library(pal4_action_handlers STATIC scripting/script_player_action.cpp)
target_include_directories(pal4_action_handlers PUBLIC ..)
target_compile_features(pal4_action_handlers PUBLIC cxx_std_20)
set_target_properties(pal4_action_handlers PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_sources(pal4_portable_placement PRIVATE characters/player_action.cpp)
target_link_libraries(pal4_portable_placement PRIVATE pal4_action_handlers)
target_sources(pal4_portable_placement PRIVATE scripting/script_action_hold_release.cpp)
add_library(pal4_game_data_stats STATIC session/game_data_race_stats.cpp combat/combat_actor_status.cpp)
target_link_libraries(pal4_portable_combat PRIVATE pal4_game_data_stats)
target_include_directories(pal4_game_data_stats PUBLIC ..)
target_compile_features(pal4_game_data_stats PUBLIC cxx_std_20)
set_target_properties(pal4_game_data_stats PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_player_magic_learning STATIC characters/player_magic_learning.cpp
    combat/magic_window_click_handler.cpp base/indexed_key_value_collection.cpp
    base/indexed_sorted_value_arrays.cpp characters/player_stat_slots.cpp)
target_link_libraries(pal4_player_magic_learning PUBLIC pal4_portable_actor pal4_game_data_stats)
target_compile_features(pal4_player_magic_learning PUBLIC cxx_std_20)
set_target_properties(pal4_player_magic_learning PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(pal4_player_magic_learning PRIVATE /W4 /WX)
else()
    target_compile_options(pal4_player_magic_learning PRIVATE -Wall -Wextra -Werror)
endif()
target_sources(pal4_portable_placement PRIVATE characters/player_equipment.cpp inventory/equipment_inventory.cpp base/collection_slot_group.cpp characters/original_player_data.cpp scripting/script_player_equipment.cpp scripting/script_player_attribute_sync.cpp inventory/inventory_item_slots.cpp scripting/script_inventory_text.cpp)
target_sources(pal4_portable_placement PRIVATE scripting/script_party_membership.cpp characters/player_manager_slot_inventory_state.cpp)
target_link_libraries(pal4_portable_placement PRIVATE pal4_game_data_stats)
target_link_libraries(pal4_portable_placement PUBLIC pal4_portable_actor pal4_portable_world)
target_include_directories(pal4_portable_placement PRIVATE ..)
set_target_properties(pal4_portable_placement PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_portable_combat_records STATIC combat/original_combat_data.cpp session/game_data_monster_collection_processor.cpp
    saves/native_player_basic_field_schema.cpp
    saves/native_player_field_schema.cpp
    session/game_data_race_registry.cpp session/game_data_structure_registry.cpp
    session/game_data_resource_names.cpp resources/game_database_static_text.cpp
    session/game_data_role_field_names.cpp session/game_data_role_registry.cpp
    scripting/script_binding_catalog.cpp
    session/game_data_structure_state.cpp)
target_include_directories(pal4_portable_combat_records PUBLIC .. ..)
target_compile_features(pal4_portable_combat_records PUBLIC cxx_std_20)
set_target_properties(pal4_portable_combat_records PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_portable_combat_records PUBLIC pal4_portable_original_database pal4_game_data_stats)
target_sources(pal4_portable_combat_records PRIVATE session/game_data_est_registry.cpp)
target_link_libraries(pal4_portable_combat PUBLIC pal4_portable_combat_records)
target_link_libraries(pal4_portable_actor PUBLIC pal4_portable_combat_records)
add_executable(pal4_portable_combat_skill_system_owner_contract EXCLUDE_FROM_ALL
    ../tests/combat/combat_skill_system_owner_tests.cpp)
target_link_libraries(pal4_portable_combat_skill_system_owner_contract PRIVATE
    pal4_portable_combat pal4_portable_combat_records)
add_library(pal4_portable_movement STATIC characters/movement.cpp)
add_library(pal4_portable_feedback STATIC characters/pal_actor_control_damage_feedback.cpp
    ../ui/game/ui_text_image_overlay.cpp ../ui/game/ui_text_image_animation.cpp characters/animation_event_queue.cpp)
target_include_directories(pal4_portable_feedback PUBLIC ..)
target_compile_features(pal4_portable_feedback PUBLIC cxx_std_20)
set_target_properties(pal4_portable_feedback PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_world_material_filtering STATIC effects/world_material_filtering.cpp
    scene/game_world_material_params.cpp compat/rw_material_flags.cpp)
target_include_directories(pal4_world_material_filtering PUBLIC .. ..)
target_compile_features(pal4_world_material_filtering PUBLIC cxx_std_20)
target_compile_options(pal4_world_material_filtering PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Werror>)
set_target_properties(pal4_world_material_filtering PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_executable(pal4-world-material-filtering-test EXCLUDE_FROM_ALL ../tests/graphics/world_material_filtering_test.cpp)
target_link_libraries(pal4-world-material-filtering-test PRIVATE pal4_world_material_filtering)
add_library(pal4_portable_arena STATIC scene/arena.cpp scene/arena_source.cpp scene/scene_events.cpp
    scene/game_arena_clump_callbacks.cpp scripting/script_event_volume_visibility.cpp objects/pal_game_object_factory_script.cpp)
target_sources(pal4_portable_arena PRIVATE scene/water_sequence.cpp)
target_link_libraries(pal4_portable_arena PUBLIC pal4_world_material_filtering PRIVATE pal4_ui_xml)
target_sources(pal4_portable_arena PRIVATE base/local_float_frame.cpp base/local_float_player_carrier.cpp scene/machine_frame.cpp tasks/task_state_views.cpp scene/gob_machine.cpp scene/gob_local_float.cpp scripting/script_object_task_runtime.cpp)
target_sources(pal4_portable_arena PRIVATE scene/machine_reward_runtime.cpp tasks/get_item_task.cpp)
target_sources(pal4_portable_arena PRIVATE scene/gob_get_item.cpp)
target_sources(pal4_portable_arena PRIVATE scene/machine_action_runtime.cpp tasks/action_task_object.cpp base/string_case_utilities.cpp session/game_data_static_paths.cpp)
target_sources(pal4_portable_arena PRIVATE scene/machine_task_owner.cpp scene/gob_machine_task_builder.cpp scene/gob_machine_trigger.cpp scene/gob_machine_inventory.cpp tasks/time_wait_task.cpp tasks/touch_other_task.cpp)
target_sources(pal4_portable_arena PRIVATE tasks/even_rotate_task.cpp)
target_sources(pal4_portable_arena PRIVATE scene/machine_move_runtime.cpp scene/machine_start_rollback_runtime.cpp scene/machine_control_runtime.cpp scene/machine_active_object_runtime.cpp scene/machine_camera_runtime.cpp scene/machine_script_runtime.cpp scene/machine_quake_runtime.cpp characters/move_task.cpp tasks/start_task.cpp tasks/rollback_task.cpp tasks/stored_transform_task.cpp tasks/lock_control_task.cpp objects/active_object_task.cpp objects/active_object_task_init.cpp objects/active_object_task_spawn.cpp scripting/script_task.cpp scene/camera_sequence_task.cpp)
target_sources(pal4_portable_arena PRIVATE resources/legacy_crc32.cpp tasks/rotate_task.cpp characters/movement_task.cpp)
target_sources(pal4_portable_arena PRIVATE scene/scene_machine.cpp scene/gob_machine_control.cpp
    scene/gob_obstacle_combat_callback.cpp scene/gob_obstacle.cpp scene/gob_obstacle_physics.cpp
    characters/move_self_rotate_task.cpp)
target_sources(pal4_portable_arena PRIVATE scene/machine_services.cpp)
target_link_libraries(pal4_portable_arena PRIVATE pal4_portable_script)
target_sources(pal4_portable_arena PRIVATE scene/player_random_position.cpp scripting/script_random_player_position.cpp)
target_link_libraries(pal4_portable_arena PRIVATE pal4_gameplay_crt_random pal4_portable_game_math)
add_executable(pal4-world-material-original-test EXCLUDE_FROM_ALL ../tests/graphics/world_material_original_test.cpp)
target_link_libraries(pal4-world-material-original-test PRIVATE pal4_portable_arena)
add_library(pal4_portable_skill_state STATIC scene/arena_skill_state.cpp scripting/script_arena_skill_state.cpp
    scene/arena_skill_manager.cpp scene/arena_skill_object_iteration.cpp
    scene/arena_actor_resource.cpp base/record_array12.cpp base/collection_pointer_array.cpp)
target_include_directories(pal4_portable_skill_state PUBLIC .. ..)
target_compile_features(pal4_portable_skill_state PUBLIC cxx_std_20)
set_target_properties(pal4_portable_skill_state PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(pal4_portable_skill_state PRIVATE /W4 /WX)
else()
    target_compile_options(pal4_portable_skill_state PRIVATE -Wall -Wextra -Werror)
endif()
add_library(pal4_png STATIC ../third_party/lodepng/lodepng.cpp)
add_library(pal4_bcdec STATIC ../third_party/bcdec/bcdec.c)
target_include_directories(pal4_bcdec SYSTEM PUBLIC ../third_party/bcdec)
set_target_properties(pal4_bcdec PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_dds_codec STATIC effects/dds_texture.cpp)
target_include_directories(pal4_dds_codec PUBLIC ..)
target_link_libraries(pal4_dds_codec PRIVATE pal4_bcdec)
target_compile_features(pal4_dds_codec PUBLIC cxx_std_20)
target_compile_options(pal4_dds_codec PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Werror;-ffp-contract=off>)
set_target_properties(pal4_dds_codec PROPERTIES POSITION_INDEPENDENT_CODE ON)

target_include_directories(pal4_png PUBLIC ../third_party/lodepng)
target_compile_definitions(pal4_png PUBLIC LODEPNG_NO_COMPILE_DISK)
set_target_properties(pal4_png PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_sources(pal4_portable_scene_data PRIVATE effects/effect_sequence_anim.cpp
    tasks/sequence_anim_object.cpp tasks/sequence_anim_configuration.cpp
    tasks/sequence_anim_updater.cpp tasks/sequence_anim_control.cpp
    tasks/sequence_anim_properties.cpp tasks/sequence_anim_playback_facet.cpp
    tasks/sequence_anim_playback_mode.cpp tasks/sequence_anim_task_slot_resolver.cpp
    tasks/sequence_anim_queue.cpp)
target_sources(pal4_portable_scene_data PRIVATE effects/image_texture.cpp effects/effect_texture.cpp effects/effect_cylinder.cpp
    effects/cylinder_object.cpp effects/cylinder_object_config.cpp effects/cylinder_object_transform.cpp
    effects/cylinder_object_color.cpp effects/cylinder_object_visibility.cpp effects/cylinder_object_update.cpp
    objects/visual_model.cpp effects/effect_system_object_f_facet.cpp effects/effect_base_access.cpp)
target_sources(pal4_portable_scene_data PRIVATE effects/effect_thunder.cpp
    effects/thunder_configuration.cpp effects/thunder_object.cpp
    effects/thunder_visual_path.cpp effects/thunder_visual_timer.cpp
    effects/thunder_properties.cpp effects/thunder_color.cpp
    effects/thunder_task_slot_resolver.cpp effects/thunder_control.cpp effects/thunder_updater.cpp)
target_sources(pal4_portable_scene_data PRIVATE combat/combat_weapon_hef.cpp)
add_executable(pal4_combat_weapon_hef_original_contract EXCLUDE_FROM_ALL ../tests/combat/combat_weapon_hef_original.cpp)
target_link_libraries(pal4_combat_weapon_hef_original_contract PRIVATE pal4_portable_scene_data pal4_portable_arena)
target_sources(pal4_portable_scene_data PRIVATE effects/effect_dynamic_strip.cpp
    effects/dynamic_strip_object.cpp effects/dynamic_strip_object_config.cpp
    effects/dynamic_strip_visual_setup.cpp effects/dynamic_strip_frame_properties.cpp
    effects/dynamic_strip_visual_cleanup.cpp effects/dynamic_strip_collection_clear.cpp
    effects/dynamic_strip_visual_update.cpp effects/dynamic_strip_object_update.cpp
    effects/dynamic_strip_object_facets.cpp tasks/dynamic_strip_task_slot_resolver.cpp
    effects/dynamic_strip_visual_render.cpp effects/dynamic_strip_revolute_frame.cpp
    effects/effect_strip.cpp effects/strip_object.cpp effects/strip_task_slot_resolver.cpp effects/strip_revolute_frame.cpp effects/strip_queue.cpp
    effects/effect_rump_shadow.cpp tasks/rump_shahdow_task.cpp
    tasks/rump_shahdow_task_config.cpp tasks/rump_shahdow_task_initialization.cpp
    tasks/rump_shahdow_task_update.cpp effects/cylinder_object_queue.cpp
    effects/strip_configuration.cpp effects/strip_control.cpp effects/strip_properties.cpp
    effects/strip_frame.cpp effects/strip_color.cpp effects/strip_updater.cpp
    effects/strip_world_facet.cpp effects/strip_atomic_object.cpp math/geo_plane.cpp)
target_sources(pal4_portable_scene_data PRIVATE effects/effect_billboard.cpp
    effects/effect_system_object_f.cpp effects/effect_system_object_f_config.cpp
    effects/effect_system_object_f_queue.cpp
    effects/effect_system_object_f_access.cpp effects/effect_system_object_f_color.cpp
    effects/effect_system_object_f_frame.cpp effects/effect_system_object_f_transform.cpp
    effects/effect_visual_object.cpp)
target_include_directories(pal4_portable_scene_data SYSTEM PRIVATE ../third_party/librw)
target_link_libraries(pal4_portable_scene_data PRIVATE librw pal4_rw_math_compat)
target_sources(pal4_portable_scene_data PRIVATE effects/effect_clump.cpp effects/effect_particle_message.cpp effects/rtk_prt_std_atomic_revolute_frame.cpp
    scene/clump_object.cpp scene/clump_object_control.cpp scene/clump_object_color.cpp scene/clump_object_frame.cpp
    scene/clump_object_visibility.cpp scene/clump_object_transform.cpp scene/clump_object_update.cpp
    scene/clump_object_aim.cpp scene/clump_object_queue.cpp scene/clump_task_slot_resolver.cpp
    math/frame_rotation.cpp math/librw_frame_rotation.cpp)
target_link_libraries(pal4_portable_scene_data PRIVATE pal4_portable_actor pal4_portable_game_math)
target_sources(pal4_portable_scene_data PRIVATE ../media/audio/effect_sound.cpp ../media/audio/sound3d_object.cpp
    ../media/audio/sound3d_configuration.cpp ../media/audio/sound3d_control.cpp ../media/audio/sound3d_playback_facet.cpp
    tasks/play_sound3d_task.cpp ../media/audio/sound3d_task_slot_resolver.cpp)
target_sources(pal4_portable_script PRIVATE ../media/audio/effect_audio.cpp)
target_sources(pal4_portable_scene_data PRIVATE effects/effect_range_random.cpp effects/effect_random.cpp
    scene/position_task.cpp scene/position_task_config.cpp scene/position_task_motion.cpp
    effects/effect_task_slot_resolver.cpp)
target_sources(pal4_portable_scene_data PRIVATE ../ui/game/ui_world.cpp)
target_link_libraries(pal4_portable_scene_data PUBLIC pal4_portable_uv_animation)
target_sources(pal4_portable_scene_data PRIVATE scene/scene_paths_read.cpp scene/world_path_planner.cpp)

target_link_libraries(pal4_portable_scene_data PRIVATE pal4_png PUBLIC pal4_dds_codec pal4_portable_world)
target_sources(pal4_portable_arena PRIVATE ../ui/game/minimap.cpp scene/minimap_file_loader.cpp
    scene/minimap_grid_state.cpp scene/minimap_sprite_loader.cpp)
target_sources(pal4_portable_arena PRIVATE scene/minimap_manager.cpp scene/minimap_texture_state.cpp scene/minimap_collection.cpp scene/minimap_icon_object.cpp)
target_sources(pal4_portable_arena PRIVATE characters/animation_table.cpp characters/animation_script_loader.cpp
    characters/animation_script_record_array.cpp characters/animation_script_record.cpp)
target_sources(pal4_portable_arena PRIVATE scene/gob_clump_adapter.cpp scene/scene_objects.cpp scripting/script_object_visibility.cpp
    scripting/script_object_timed_move.cpp
    scripting/script_object_timed_scale.cpp
    scripting/script_object_blend.cpp
    scene/game_arena_script_clump_callbacks.cpp scene/gob_object_base.cpp scene/gob_action.cpp
    scene/gob_normal_script.cpp objects/pal_game_object_manager_visit.cpp scripting/script_object_research.cpp
    scripting/script_object_touch.cpp)
target_sources(pal4_portable_arena PRIVATE scene/scene_pathways.cpp characters/monster_scene_resources.cpp characters/monster_scene_runtime.cpp characters/monster_scene_frame.cpp characters/monster_scene_actor.cpp characters/monster_scene_actors.cpp characters/monster_player_view.cpp scene/pathway_grid.cpp scene/pathway_grid_query.cpp)

target_sources(pal4_portable_arena PRIVATE scene/gob_sound.cpp scene/gob_sound_config.cpp scene/gob_sound_tick.cpp)
target_sources(pal4_portable_arena PRIVATE characters/monster_secondary_obstacles.cpp characters/monster_movement_world.cpp objects/object_random_movement_lifecycle.cpp scene/spatial_grid.cpp
    scene/spatial_grid_node.cpp scene/spatial_grid_query.cpp scene/spatial_grid_wrapper.cpp
    scene/grid_node_object.cpp scene/grid_manager_members.cpp scene/grid_manager_members_elements.cpp
    characters/behavior_path_endpoint_movement.cpp characters/behavior_path_endpoint_distance.cpp base/dword_slot_fill.cpp)

target_sources(pal4_portable_arena PRIVATE characters/monster_path_restore.cpp characters/monster_path_endpoint_restore.cpp characters/monster_random_point_restore.cpp)
target_sources(pal4_portable_arena PRIVATE characters/monster_path_save.cpp characters/monster_path_endpoint_save.cpp characters/monster_random_point_save.cpp)
target_sources(pal4_portable_arena PRIVATE characters/monster_animation_flag_restore.cpp characters/monster_animation_flag_save.cpp)
target_sources(pal4_portable_arena PRIVATE characters/npc_path_endpoint_restore.cpp characters/npc_path_endpoint_save.cpp
    characters/npc_animation_flag_restore.cpp characters/npc_animation_flag_save.cpp
    characters/npc_random_point_restore.cpp characters/npc_random_point_save.cpp
    objects/game_object_orientation_updater.cpp)
target_sources(pal4_portable_arena PRIVATE characters/monster_movement_behavior.cpp characters/monster_behavior_scheduler.cpp characters/monster_behavior_manager_update.cpp scripting/script_event_processor.cpp scripting/script_event_data.cpp)
target_sources(pal4_portable_arena PRIVATE characters/monster_behavior_manager_target.cpp)
target_sources(pal4_portable_arena PRIVATE characters/monster_behavior_construction.cpp characters/monster_combat_parameter_callback.cpp)
target_sources(pal4_portable_arena PRIVATE characters/monster_behavior_component.cpp
    characters/monster_behavior_cleanup.cpp
    characters/monster_pursuit_entry.cpp)
target_sources(pal4_portable_arena PRIVATE characters/monster_object_members.cpp)
target_sources(pal4_portable_arena PRIVATE characters/monster_component_source.cpp)
target_sources(pal4_portable_actor PRIVATE characters/actor_resource_pose.cpp resources/game_resource_manager_load_finalize.cpp)
target_sources(pal4_portable_arena PRIVATE characters/actor_resource_initialization.cpp characters/actor_resource_assets.cpp scene/scene_object_resource.cpp resources/game_resource_manager.cpp resources/config_data.cpp resources/game_config_state.cpp)

target_sources(pal4_portable_arena PRIVATE characters/actor_resource_frame.cpp)
target_link_libraries(pal4_portable_arena PRIVATE pal4_portable_resource_frame_policy)

target_sources(pal4_portable_arena PRIVATE characters/monster_base_motion.cpp characters/monster_proximity.cpp characters/monster_proximity_checker.cpp characters/monster_pursuit_paths.cpp characters/monster_pursuit_collision_speed.cpp characters/monster_pursuit_frame.cpp characters/monster_interaction.cpp characters/monster_encounter_storage.cpp characters/monster_interaction_processor.cpp characters/monster_behavior_pursuit.cpp)
target_sources(pal4_portable_arena PRIVATE characters/monster_combat_collector.cpp characters/monster_combat_position_dispatcher.cpp characters/monster_combat_interaction_callback.cpp characters/monster_action_dispatcher.cpp)
target_sources(pal4_portable_arena PRIVATE characters/monster_combat_handoff.cpp combat/game_combat_handoff.cpp)
target_sources(pal4_portable_arena PRIVATE characters/monster_collision_callbacks.cpp)
target_sources(pal4_portable_arena PRIVATE session/monster_scene_owner.cpp characters/monster_scene_gameplay.cpp
    combat/handoff.cpp combat/combat_property_writer.cpp
    characters/monster_scene_interaction.cpp
    characters/monster_scene_actions.cpp characters/monster_object_interaction_callback.cpp
    characters/monster_scene_skills.cpp characters/monster_distance_trigger.cpp
    characters/monster_scene_registration.cpp characters/monster_scene_collision.cpp
    characters/active_character_fade.cpp scene/game_world_fade_queue.cpp
    scene/camera_render_object.cpp)
target_link_libraries(pal4_portable_arena PRIVATE pal4_portable_feedback pal4_portable_sound pal4_portable_skill_state pal4_portable_game_camera
    pal4_portable_combat_request pal4_gameplay_crt_random)

# Original frame dispatch depends on arena interaction. Keep these units out
# of the actor resource library so plain model users do not acquire that cycle.
target_sources(pal4_portable_arena PRIVATE characters/controller_original.cpp
    characters/pal_actor_control_status_lifecycle.cpp
    characters/pal_actor_control_status_mode.cpp scripting/script_status_mode.cpp characters/pal_actor_control_player_status.cpp
    scripting/game_console.cpp scripting/pal_console.cpp
    characters/controller_invincibility.cpp characters/pal_actor_control_frame.cpp
    characters/pal_actor_control_dispatch.cpp characters/pal_actor_control_invincibility.cpp
    characters/pal_actor_control_yaw_input.cpp characters/pal_actor_control_movement.cpp)
target_sources(pal4_portable_arena PRIVATE scene/scene_climb.cpp scene/gob_climb.cpp)
target_link_libraries(pal4_portable_arena PRIVATE pal4_ui_xml)

target_sources(pal4_portable_arena PRIVATE characters/monster_orientation.cpp characters/monster_path_endpoint_update.cpp
    objects/base_object_orientation.cpp objects/base_object_child_transform.cpp)

target_sources(pal4_portable_arena PRIVATE characters/monster_movement.cpp objects/object_random_movement_update.cpp
    objects/object_movement_processor.cpp objects/object_collision_processor.cpp
    objects/object_collision_time.cpp objects/object_complex_collision.cpp objects/object_collision_candidate.cpp
    characters/behavior_path_collision_state.cpp objects/object_random_movement_collision.cpp
    objects/object_random_movement_state.cpp math/vector3_operations.cpp)

target_sources(pal4_portable_arena PRIVATE characters/behavior_helper_configuration.cpp scene/grid_manager.cpp scene/grid_manager_base.cpp
    characters/behavior_path_endpoint_helper.cpp characters/behavior_path_endpoint_initialize.cpp
    objects/object_derived_lifecycle.cpp objects/object_extended_lifecycle.cpp objects/object_movement_reset.cpp
    session/global_render_state.cpp scene/grid_vector_statics.cpp)

target_sources(pal4_portable_arena PRIVATE characters/behavior_helper_physics.cpp
    scene/grid_manager_motion.cpp scene/grid_manager_physics.cpp scene/grid_manager_direction.cpp
    scene/grid_vector_math.cpp objects/object_movement_vectors.cpp objects/object_movement_scalars.cpp
    objects/object_transform_basis.cpp)

target_sources(pal4_portable_arena PRIVATE characters/monster_behavior_tasks.cpp characters/behavior_atomic_dispatcher.cpp characters/pal_behavior_tasks.cpp characters/pal_behavior_class_one.cpp scene/scene_monster_instances.cpp scene/scene_npcs.cpp scene/game_arena_script_character_callbacks.cpp
    scene/game_arena_npc_item_callbacks.cpp objects/base_object_activity.cpp)
target_sources(pal4_portable_arena PRIVATE scene/scene_interaction.cpp
    characters/pal_actor_control_dialog.cpp
    characters/pal_actor_control_effect_selector.cpp characters/pal_actor_control_interaction.cpp
    resources/game_section_executor.cpp)
target_sources(pal4_portable_arena PRIVATE scripting/script_object_action.cpp)
target_sources(pal4_portable_arena PRIVATE characters/npc_action.cpp characters/npc_walk.cpp characters/npc_blend.cpp characters/npc_flight.cpp scripting/script_npc_fly_move.cpp scripting/script_player_blend.cpp characters/npc_manager_closest_finder.cpp)
target_sources(pal4_portable_arena PRIVATE scripting/script_monster_blend.cpp)
target_link_libraries(pal4_portable_arena PRIVATE pal4_portable_placement)
target_link_libraries(pal4_portable_arena PRIVATE pal4_action_handlers)
target_link_libraries(pal4_portable_arena PRIVATE pal4_png)
target_link_libraries(pal4_portable_arena PUBLIC pal4_portable_package pal4_portable_scene_data pal4_portable_actor pal4_portable_world)
set_target_properties(pal4_portable_arena PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_portable_combat_models STATIC combat/combat_monster_model.cpp combat/combat_player_model.cpp combat/combat_live_stats.cpp characters/player_property_validator.cpp characters/actor_manager_combat_actor_events.cpp characters/actor_manager_combat_stats.cpp characters/actor_manager_owned_slot.cpp)
target_sources(pal4_portable_combat_models PRIVATE combat/combat_roster.cpp combat/combat_stage_entry.cpp combat/combat_actor_registry.cpp)
target_sources(pal4_portable_combat_models PRIVATE
    characters/actor_animation_alpha.cpp
    combat/combat_player_state_events.cpp
    characters/actor_manager_player_stat_refresh.cpp
    characters/actor_manager_action.cpp
    characters/actor_damage_event_setters.cpp
    combat/combat_actor_start.cpp combat/combat_monster_state_events.cpp combat/combat_actor_event_callbacks.cpp
    combat/combat_system_manager_events.cpp combat/combat_monster_alive_events.cpp
    session/system_manager_handlers.cpp session/system_manager_update.cpp session/system_event_router_tree.cpp
    characters/actor_manager_selection.cpp characters/actor_manager_state_events.cpp scripting/script_property_forwarders.cpp combat/combat_dialog_property_callbacks.cpp
    combat/combat_model_binding.cpp
    combat/combat_model_pool.cpp
    combat/combat_player_model_cache.cpp
    combat/combat_world_scene.cpp
    combat/combat_model_lifecycle.cpp
    combat/combat_player_equipment.cpp
    characters/player_manager_slot_equipment.cpp
    characters/actor_manager_player_equipment_attachments.cpp
    characters/actor_manager_player_animation_cache.cpp
    characters/actor_manager_player_stage_lifecycle.cpp
    characters/actor_manager_model_pool_policy.cpp
    characters/actor_model_attachment.cpp
    characters/actor_manager_combat_resource.cpp)
add_library(pal4_portable_event_router STATIC scripting/native_script_event_router.cpp)
target_include_directories(pal4_portable_event_router PUBLIC ..)
target_compile_features(pal4_portable_event_router PUBLIC cxx_std_20)
set_target_properties(pal4_portable_event_router PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_portable_combat_models PUBLIC pal4_portable_event_router pal4_game_data_stats)
target_link_libraries(pal4_portable_combat_models PUBLIC pal4_actor_facet_event_record)
target_compile_features(pal4_portable_combat_models PUBLIC cxx_std_20)
set_target_properties(pal4_portable_combat_models PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_portable_combat_models PUBLIC pal4_portable_combat_records pal4_portable_arena)
target_sources(pal4_portable_combat_models PRIVATE characters/actor_damage_accessors.cpp)

# Concrete Combat providers reuse the shared original algorithms; keep their
# dependency direction independent of the chapter/application composition.
add_library(pal4_combat_property_chain STATIC combat/combat_property_chain.cpp
    scripting/script_property_chain.cpp scripting/script_object_factory.cpp
    characters/actor_property_count_callbacks.cpp)
target_link_libraries(pal4_combat_property_chain PUBLIC pal4_portable_combat_models)
set_target_properties(pal4_combat_property_chain PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_combat_skill_execution STATIC combat/combat_skill_execution.cpp
    scene/scene_player_passive_skills.cpp
    combat/portable_combat_actor_state_queries.cpp characters/actor_manager_property_state.cpp
    combat/combat_actor_action_events.cpp characters/actor_manager_action_events.cpp
    combat/combat_stunt_impact_consumer.cpp combat/stunt_task.cpp
    characters/actor_manager_property_events.cpp characters/actor_manager_skill_action.cpp
    characters/actor_manager_skill_events.cpp combat/combat_action_effects.cpp
    combat/combat_action_followups.cpp
    combat/combat_conditional_actions.cpp combat/combat_conditional_event_dispatch.cpp
    combat/combat_effect_handle_action.cpp
    combat/combat_event_list_dispatch.cpp
    combat/combat_event_object_builder.cpp combat/combat_event_object_record.cpp
    combat/combat_event_outcome.cpp combat/combat_float_comparison_event.cpp
    combat/combat_probability_calculator.cpp combat/combat_probability_outcome.cpp
    combat/combat_target_event_handler.cpp combat/combat_random_condition_response.cpp
    combat/combat_random_selection.cpp
    scripting/script_skill_collection.cpp
    scripting/script_skill_context.cpp scripting/script_skill_collection_batch.cpp
    scripting/script_skill_global_record.cpp scripting/script_facet_virtual_thunks.cpp
    session/game_data_record_text.cpp)
target_link_libraries(pal4_combat_skill_execution PUBLIC pal4_combat_property_chain pal4_portable_combat)
set_target_properties(pal4_combat_skill_execution PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_combat_scene_render STATIC combat/combat_scene_render.cpp combat/combat_frame_owner.cpp
    combat/combat_actor_resource.cpp scene/world_manager_scene_initializer.cpp
    effects/matfx_world_sector_pipeline.cpp
    combat/combat_actor_instance_bounds.cpp
    combat/combat_scene_frame_runtime.cpp combat/combat_target_input_owner.cpp effects/render_system_function_dispatcher.cpp
    combat/combat_system_render_callback.cpp characters/actor_manager_target_selection_controller.cpp)
target_link_libraries(pal4_combat_scene_render PUBLIC pal4_portable_combat_models pal4_portable_game_camera pal4_portable_combat)
set_target_properties(pal4_combat_scene_render PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_combat_start_owner STATIC combat/combat_start_owner.cpp
    combat/combat_start_ready_owner.cpp combat/combat_start_input_callback_provider.cpp
    combat/combat_prepare_event_owner.cpp combat/combat_prepare_playback_services.cpp
    combat/combat_system_manager_aoe_event_owner.cpp combat/combat_system_manager_aoe_runtime.cpp
    session/system_manager_aoe.cpp)
add_executable(pal4_combat_system_manager_aoe_event_owner_contract EXCLUDE_FROM_ALL ../tests/combat/combat_system_manager_aoe_event_owner_tests.cpp)
target_link_libraries(pal4_combat_system_manager_aoe_event_owner_contract PRIVATE pal4_combat_start_owner)
add_executable(pal4_combat_prepare_event_owner_contract EXCLUDE_FROM_ALL ../tests/combat/combat_prepare_event_owner_contract_tests.cpp)
target_link_libraries(pal4_combat_prepare_event_owner_contract PRIVATE pal4_combat_start_owner)
add_executable(pal4_combat_start_input_provider_contract EXCLUDE_FROM_ALL ../tests/combat/combat_start_input_callback_provider_tests.cpp)
target_link_libraries(pal4_combat_start_input_provider_contract PRIVATE pal4_combat_start_owner)
target_link_libraries(pal4_combat_start_owner PUBLIC pal4_combat_scene_render
    pal4_chapter_combat_composition pal4_combat_skill_execution)
set_target_properties(pal4_combat_start_owner PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_combat_actor_attack_events STATIC characters/actor_manager_attack_events.cpp)
target_compile_features(pal4_combat_actor_attack_events PUBLIC cxx_std_20)
target_include_directories(pal4_combat_actor_attack_events PUBLIC ..)
set_target_properties(pal4_combat_actor_attack_events PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_combat_reaction_owner STATIC combat/combat_reaction_owner.cpp
    combat/combat_status_tasks.cpp characters/actor_direction_tasks.cpp)
target_link_libraries(pal4_combat_reaction_owner PUBLIC pal4_combat_skill_execution pal4_combat_actor_attack_events)
target_compile_options(pal4_combat_reaction_owner PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall;-Wextra;-Werror;-ffp-contract=off>)
set_target_properties(pal4_combat_reaction_owner PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_executable(pal4_combat_reaction_owner_contract EXCLUDE_FROM_ALL ../tests/combat/combat_reaction_owner_tests.cpp)
target_link_libraries(pal4_combat_reaction_owner_contract PRIVATE pal4_combat_reaction_owner)
add_executable(pal4_q01_collision_reuse_contract EXCLUDE_FROM_ALL ../tests/scene/original_q01_actor_dff_reuse_bench.cpp)
target_link_libraries(pal4_q01_collision_reuse_contract PRIVATE pal4_portable_arena pal4_portable_original_database)
target_compile_options(pal4_q01_collision_reuse_contract PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall;-Wextra;-Werror;-ffp-contract=off>)
foreach(provider IN ITEMS pal4_combat_property_chain pal4_combat_skill_execution pal4_combat_scene_render pal4_combat_start_owner)
    target_compile_options(${provider} PRIVATE
        $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall;-Wextra;-Werror;-ffp-contract=off>
        $<$<CXX_COMPILER_ID:MSVC>:/fp:strict>)
endforeach()
foreach(contract IN ITEMS property_chain skill_execution start_lifecycle)
    add_executable(pal4_combat_${contract}_contract EXCLUDE_FROM_ALL ../tests/combat/combat_${contract}_tests.cpp)
endforeach()
target_link_libraries(pal4_combat_property_chain_contract PRIVATE pal4_combat_property_chain)
target_link_libraries(pal4_combat_skill_execution_contract PRIVATE pal4_combat_skill_execution pal4_combat_actor_start_factory)
target_sources(pal4_combat_skill_execution_contract PRIVATE ../tests/combat/combat_skill_router_original_fixture.cpp)
add_executable(pal4_combat_stunt_impact_contract EXCLUDE_FROM_ALL ../tests/combat/combat_stunt_impact_consumer_tests.cpp)
target_link_libraries(pal4_combat_stunt_impact_contract PRIVATE pal4_combat_skill_execution)
add_executable(pal4_combat_skill_snapshot_property_contract EXCLUDE_FROM_ALL ../tests/combat/combat_skill_snapshot_property_tests.cpp)
target_link_libraries(pal4_combat_skill_snapshot_property_contract PRIVATE pal4_combat_skill_execution)
if(TARGET pal4_librw_backend)
    # The original equipped Player's hand children require an actual GPU owner.
    add_executable(pal4_combat_start_owner_contract EXCLUDE_FROM_ALL ../tests/combat/combat_start_owner_tests.cpp)
    target_link_libraries(pal4_combat_start_owner_contract PRIVATE pal4_combat_start_owner pal4_librw_backend)
endif()
target_link_libraries(pal4_combat_start_lifecycle_contract PRIVATE pal4_combat_start_owner)
add_executable(pal4_combat_scene_render_contract EXCLUDE_FROM_ALL ../tests/combat/combat_scene_render_contract_tests.cpp)
target_link_libraries(pal4_combat_scene_render_contract PRIVATE pal4_combat_scene_render)
add_executable(pal4_combat_frame_owner_contract EXCLUDE_FROM_ALL ../tests/combat/combat_frame_owner_contract_tests.cpp)
target_link_libraries(pal4_combat_scene_render PUBLIC pal4_geometry_queue_order)
target_link_libraries(pal4_combat_scene_render PUBLIC pal4_portable_world_uv)
target_link_libraries(pal4_combat_frame_owner_contract PRIVATE pal4_combat_scene_render)
add_executable(pal4_combat_scene_frame_runtime_contract EXCLUDE_FROM_ALL ../tests/combat/combat_scene_frame_runtime_tests.cpp)
target_link_libraries(pal4_combat_scene_frame_runtime_contract PRIVATE pal4_combat_scene_render)
target_link_libraries(pal4_portable_movement PUBLIC pal4_portable_world)
target_include_directories(pal4_portable_movement PRIVATE ..)
set_target_properties(pal4_portable_movement PROPERTIES POSITION_INDEPENDENT_CODE ON)
set_target_properties(pal4_portable_world PROPERTIES POSITION_INDEPENDENT_CODE ON)
set_target_properties(pal4_portable_scene pal4_portable_actor PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(pal4_portable_csb PUBLIC /utf-8)
    target_compile_options(pal4_portable_placement PRIVATE /W4 /WX)
    target_compile_options(pal4_portable_arena PRIVATE /W4 /WX)
    target_compile_options(pal4_portable_scene_data PRIVATE /W4 /WX)
    target_compile_options(pal4_portable_scene PUBLIC /utf-8)
    target_compile_options(pal4_portable_scene PRIVATE /W4 /WX)
    target_compile_options(pal4_portable_actor PRIVATE /W4 /WX)
    target_compile_options(pal4_portable_world PRIVATE /W4 /WX)
    # Shared diagnostic headers use portable C runtime APIs (getenv/fopen).
    target_compile_definitions(pal4_portable_world PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(pal4_portable_movement PRIVATE /W4 /WX)
    target_compile_options(pal4_portable_script PRIVATE /W4 /WX)
else()
    target_compile_options(pal4_portable_placement PRIVATE -Wall -Wextra -Werror)
    target_compile_options(pal4_portable_arena PRIVATE -Wall -Wextra -Werror)
    target_compile_options(pal4_portable_scene_data PRIVATE -Wall -Wextra -Werror)
    target_compile_options(pal4_portable_scene PRIVATE -Wall -Wextra -Werror)
    target_compile_options(pal4_portable_actor PRIVATE -Wall -Wextra -Werror)
    target_compile_options(pal4_portable_world PRIVATE -Wall -Wextra -Werror)
    target_compile_options(pal4_portable_movement PRIVATE -Wall -Wextra -Werror)
    target_compile_options(pal4_portable_script PRIVATE -Wall -Wextra -Werror)
endif()
add_library(pal4_portable_camera_tracks STATIC scene/camera_tracks.cpp scene/camera_track_geometry.cpp
    scripting/script_camera_sequences.cpp scene/camera_task_object.cpp
    scene/camera_task_playback.cpp scene/camera_task_update.cpp scene/camera_task_orientation.cpp
    tasks/gom_task_container.cpp tasks/gom_task_base.cpp)
target_link_libraries(pal4_portable_camera_tracks PRIVATE pal4_portable_game_math pal4_png pal4_rw_math_compat librw)
target_include_directories(pal4_portable_camera_tracks PUBLIC .. PRIVATE ..)
target_include_directories(pal4_portable_camera_tracks SYSTEM PRIVATE ../third_party/librw/src)
target_compile_features(pal4_portable_camera_tracks PUBLIC cxx_std_20)
target_compile_definitions(pal4_portable_camera_tracks PRIVATE PAL4_PORTABLE_RUNTIME)
target_link_libraries(pal4_portable_camera_tracks PUBLIC pal4_portable_game_camera pal4_portable_scene_data pal4_portable_script)
target_link_libraries(pal4_portable_arena PRIVATE pal4_portable_camera_tracks)
set_target_properties(pal4_portable_camera_tracks PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(pal4_portable_camera_tracks PRIVATE /W4 /WX /fp:strict)
else()
    target_compile_options(pal4_portable_camera_tracks PRIVATE -Wall -Wextra -Werror -fno-fast-math -ffp-contract=off)
endif()
# Deliberately no renderer link or native .. directories: guard the full
# gameplay host .. boundary, including retained legacy facade declarations.
add_executable(pal4-render-public-header-test EXCLUDE_FROM_ALL ../tests/core/render_public_header_test.cpp)
add_executable(pal4_portable_player_tests EXCLUDE_FROM_ALL ../tests/gameplay/player_tests.cpp)
target_link_libraries(pal4_portable_player_tests PRIVATE pal4_portable_placement pal4_portable_script pal4_portable_actor pal4_portable_arena)
target_include_directories(pal4-render-public-header-test PRIVATE .. ..)
target_compile_features(pal4-render-public-header-test PRIVATE cxx_std_20)
# Platform-free 3D resource orchestration is reusable without a GLES/CEGUI host.
add_library(pal4_portable_character_frame STATIC characters/character_frame.cpp scene/game_world_frame_processor.cpp)
target_sources(pal4_portable_character_frame PRIVATE session/shadow_frame.cpp)
target_sources(pal4_portable_character_frame PRIVATE session/fog_state.cpp scene/game_world_render_state.cpp)
add_executable(pal4-chapter-shadow-frame-tests EXCLUDE_FROM_ALL ../tests/core/shadow_frame_tests.cpp)
target_link_libraries(pal4-chapter-shadow-frame-tests PRIVATE pal4_portable_character_frame)
add_executable(pal4-world-fog-policy-tests EXCLUDE_FROM_ALL ../tests/scene/game_world_render_state_tests.cpp)
target_link_libraries(pal4-world-fog-policy-tests PRIVATE pal4_portable_character_frame)
add_executable(pal4-chapter-fog-state-tests EXCLUDE_FROM_ALL ../tests/core/fog_state_tests.cpp)
target_link_libraries(pal4-chapter-fog-state-tests PRIVATE pal4_portable_character_frame)
target_sources(pal4_portable_arena PRIVATE resources/original_fog.cpp base/fog_config.cpp)
target_include_directories(pal4_portable_character_frame PUBLIC .. ..)
target_compile_features(pal4_portable_character_frame PUBLIC cxx_std_20)
set_target_properties(pal4_portable_character_frame PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(pal4_portable_character_frame PRIVATE /W4 /WX)
else()
    target_compile_options(pal4_portable_character_frame PRIVATE -Wall -Wextra -Werror)
endif()
add_library(pal4_portable_scene_pass STATIC scene/scene_pass.cpp scene/game_world_scene_pass.cpp scene/arena_sequence_resources.cpp)
target_include_directories(pal4_portable_scene_pass PUBLIC .. PRIVATE ..)
target_link_libraries(pal4_portable_scene_pass PUBLIC pal4_geometry_queue_order PRIVATE pal4_portable_profile)
target_compile_features(pal4_portable_scene_pass PUBLIC cxx_std_20)
set_target_properties(pal4_portable_scene_pass PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_options(pal4_portable_scene_pass PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall;-Wextra;-Werror;-ffp-contract=off>
    $<$<CXX_COMPILER_ID:MSVC>:/W4;/WX;/fp:strict>)
if(BUILD_TESTING)
    add_executable(pal4_portable_scene_pass_tests ../tests/scene/scene_pass_tests.cpp)
    add_executable(pal4_actor_mask_original_tests ../tests/characters/actor_mask_original_tests.cpp)
    target_link_libraries(pal4_actor_mask_original_tests PRIVATE pal4_portable_actor pal4_portable_package pal4_portable_scene_data)
    target_link_libraries(pal4_portable_scene_pass_tests PRIVATE pal4_portable_scene_pass)
    add_test(NAME pal4_portable_scene_pass_contract COMMAND pal4_portable_scene_pass_tests)
endif()
add_library(pal4_portable_world_uv STATIC effects/world_uv_animation.cpp)
target_include_directories(pal4_portable_world_uv PUBLIC ..)
target_compile_features(pal4_portable_world_uv PUBLIC cxx_std_20)
target_link_libraries(pal4_portable_world_uv PUBLIC pal4_portable_uv_animation PRIVATE pal4_portable_arena)
set_target_properties(pal4_portable_world_uv PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_portable_chapter_renderer STATIC scene/game_scene_renderer.cpp
    ../render/librw/character_shadow_pass.cpp
    ../render/librw/tree_shadow_pass.cpp)

add_library(pal4_effect_group_renderer STATIC effects/effect_group_renderer.cpp)
target_include_directories(pal4_effect_group_renderer PUBLIC ..)
target_compile_features(pal4_effect_group_renderer PUBLIC cxx_std_20)
target_link_libraries(pal4_effect_group_renderer PUBLIC pal4_portable_scene_data)
set_target_properties(pal4_effect_group_renderer PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_portable_chapter_renderer PRIVATE pal4_effect_group_renderer)
target_link_libraries(pal4_portable_chapter_renderer PUBLIC pal4_portable_world_uv)
target_link_libraries(pal4_portable_chapter_renderer PRIVATE pal4_portable_combat_models)
target_link_libraries(pal4_portable_chapter_renderer PRIVATE pal4_portable_scene_pass)
target_link_libraries(pal4_portable_chapter_renderer PRIVATE pal4_geometry_queue_order)
target_include_directories(pal4_portable_chapter_renderer PUBLIC ..)
target_link_libraries(pal4_portable_chapter_renderer PUBLIC pal4_portable_arena pal4_portable_uv_animation pal4_portable_character_frame)
target_compile_features(pal4_portable_chapter_renderer PUBLIC cxx_std_20)
set_target_properties(pal4_portable_chapter_renderer PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(pal4_portable_chapter_renderer PRIVATE /W4 /WX)
else()
    target_compile_options(pal4_portable_chapter_renderer PRIVATE -Wall -Wextra -Werror)
endif()
add_library(pal4_portable_monster_graphics STATIC characters/monster_render_resources.cpp characters/monster_scene_graphics.cpp characters/monster_scene_render.cpp characters/monster_scene_lifecycle.cpp characters/monster_script_visibility.cpp scripting/script_monster_visibility.cpp)
target_sources(pal4_portable_monster_graphics PRIVATE objects/base_object_hand_effect.cpp
    objects/base_object_named_weapon.cpp objects/base_object_attached_effect.cpp)
target_link_libraries(pal4_portable_monster_graphics PRIVATE pal4_base_object_weapon)
target_link_libraries(pal4_portable_chapter_renderer PRIVATE pal4_portable_monster_graphics)
target_link_libraries(pal4_portable_monster_graphics PUBLIC pal4_portable_arena pal4_geometry_queue_order)
target_compile_features(pal4_portable_monster_graphics PUBLIC cxx_std_20)
set_target_properties(pal4_portable_monster_graphics PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(pal4_portable_monster_graphics PRIVATE /W4 /WX)
else()
    target_compile_options(pal4_portable_monster_graphics PRIVATE -Wall -Wextra -Werror)
endif()
add_library(pal4_portable_chapter_host STATIC inventory/portable_trade.cpp inventory/portable_forge.cpp session/foundry_state.cpp session/game_session.cpp scene/world_map.cpp ../app/sdl/free_control.cpp session/graphics_services.cpp session/graphics_handoff.cpp
    session/jump.cpp characters/actor_control_update.cpp characters/actor_control_display.cpp scene/clump_vector_motion.cpp)
target_sources(pal4_portable_chapter_host PRIVATE
    inventory/portable_strengthening.cpp inventory/portable_enchantment.cpp inventory/item_use_effects.cpp
    session/game_data_parameter_registry.cpp session/game_data_parameter_field_names.cpp)
target_link_libraries(pal4_portable_chapter_host PRIVATE pal4_gameplay_crt_random pal4_portable_combat_records)
target_sources(pal4_portable_chapter_host PRIVATE combat/bootstrap.cpp)
target_sources(pal4_portable_chapter_host PRIVATE ../ui/game/story_choice_presentation.cpp)
target_sources(pal4_portable_chapter_host PRIVATE ../ui/game/world_map_presentation.cpp)
add_library(pal4_portable_jigsaw STATIC session/jigsaw_puzzle.cpp inventory/indexed_property_grid.cpp
    ../ui/game/ui_property_grid.cpp ../ui/game/ui_property_element.cpp ../ui/game/ui_placement_rule.cpp
    ../ui/game/jigsaw_window_input.cpp)
target_include_directories(pal4_portable_jigsaw PUBLIC ..)
target_compile_features(pal4_portable_jigsaw PUBLIC cxx_std_20)
target_link_libraries(pal4_portable_jigsaw PRIVATE pal4_portable_world pal4_portable_skill_state)
set_target_properties(pal4_portable_jigsaw PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_portable_chapter_host PUBLIC pal4_portable_jigsaw)
add_executable(pal4_portable_jigsaw_tests EXCLUDE_FROM_ALL ../tests/gameplay/jigsaw_puzzle_tests.cpp)
target_link_libraries(pal4_portable_jigsaw_tests PRIVATE pal4_portable_jigsaw pal4_portable_script)
add_executable(pal4_chapter_combat_bootstrap_tests EXCLUDE_FROM_ALL ../tests/combat/bootstrap_tests.cpp)
target_link_libraries(pal4_chapter_combat_bootstrap_tests PRIVATE pal4_portable_chapter_host)
target_sources(pal4_portable_chapter_host PRIVATE scene/player_gob_attachment.cpp)
target_sources(pal4_portable_chapter_host PRIVATE session/npc_gob_attachment.cpp scripting/script_npc_hand_effect.cpp)
target_sources(pal4_portable_chapter_host PRIVATE session/ui_countdown.cpp scripting/script_ui_timer_control.cpp
    scene/minimap_scene_ui_timer.cpp scene/minimap_scene_ui_timer_script.cpp)
target_sources(pal4_portable_chapter_host PRIVATE characters/party_magic_query.cpp scripting/script_party_magic_query.cpp)
target_sources(pal4_portable_chapter_host PRIVATE resources/original_action_metadata_cache.cpp)
target_sources(pal4_portable_chapter_host PRIVATE session/render_frame.cpp)
target_sources(pal4_portable_chapter_host PRIVATE ../ui/game/loading_diagnostics.cpp)
add_library(pal4_chapter_combat_composition STATIC combat/composition.cpp)
target_link_libraries(pal4_chapter_combat_composition PUBLIC pal4_portable_combat pal4_portable_arena)
target_compile_features(pal4_chapter_combat_composition PUBLIC cxx_std_20)
set_target_properties(pal4_chapter_combat_composition PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_sources(pal4_portable_chapter_host PRIVATE
    scene/application_states.cpp combat/update_host.cpp
    combat/host_actions.cpp
    combat/configuration_binding.cpp)
target_link_libraries(pal4_portable_chapter_host PUBLIC pal4_chapter_combat_composition)
target_sources(pal4_portable_chapter_host PRIVATE session/monster_gameplay.cpp)
target_link_libraries(pal4_portable_chapter_host PUBLIC pal4_portable_chapter_renderer)
target_sources(pal4_portable_chapter_host PRIVATE session/controller_motion.cpp scene/player_binding.cpp)
target_include_directories(pal4_portable_chapter_host PUBLIC .. ..)
target_compile_features(pal4_portable_chapter_host PUBLIC cxx_std_20)
set_target_properties(pal4_portable_chapter_host PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_portable_chapter_host PUBLIC pal4_portable_monster_graphics pal4_portable_actor
    pal4_portable_world pal4_portable_movement pal4_portable_script pal4_portable_arena pal4_portable_skill_state
    pal4_portable_package pal4_portable_combat pal4_portable_game_camera
    pal4_portable_placement pal4_portable_camera_tracks)
if(MSVC)
    target_compile_options(pal4_portable_chapter_host PRIVATE /W4 /WX)
else()
    target_compile_options(pal4_portable_chapter_host PRIVATE -Wall -Wextra -Werror)
endif()
add_library(pal4_chapter_combat_prepare_settings STATIC
    combat/prepare_settings.cpp)
target_include_directories(pal4_chapter_combat_prepare_settings PUBLIC .. ..)
target_link_libraries(pal4_chapter_combat_prepare_settings PUBLIC
    pal4_portable_combat_request pal4_portable_chapter_host)
target_compile_features(pal4_chapter_combat_prepare_settings PUBLIC cxx_std_20)
set_target_properties(pal4_chapter_combat_prepare_settings PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_executable(pal4_chapter_graphics_services_contract EXCLUDE_FROM_ALL ../tests/core/graphics_services_tests.cpp)
target_link_libraries(pal4_chapter_graphics_services_contract PRIVATE pal4_portable_chapter_host)
if(BUILD_TESTING OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    # Original DFF fixture is supplied explicitly; no copyrighted data is bundled.
    add_executable(pal4_dff_collision_source_tests ../tests/core/dff_collision_source_tests.cpp)
    target_link_libraries(pal4_dff_collision_source_tests PRIVATE pal4_portable_world)
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    include(CTest)
    if(BUILD_TESTING)
        set_target_properties(pal4-render-public-header-test PROPERTIES EXCLUDE_FROM_ALL FALSE)
        add_test(NAME pal4_render_public_header_contract COMMAND pal4-render-public-header-test)
        set_target_properties(pal4-chapter-shadow-frame-tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
        add_test(NAME pal4_chapter_shadow_frame_contract COMMAND pal4-chapter-shadow-frame-tests)
        set_target_properties(pal4-world-fog-policy-tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
        add_test(NAME pal4_world_fog_policy_contract COMMAND pal4-world-fog-policy-tests)
        set_target_properties(pal4-chapter-fog-state-tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
        add_test(NAME pal4_chapter_fog_state_contract COMMAND pal4-chapter-fog-state-tests)
        set_target_properties(pal4-world-material-filtering-test PROPERTIES EXCLUDE_FROM_ALL FALSE)
        add_test(NAME pal4_world_material_filtering_contract COMMAND pal4-world-material-filtering-test)
    endif()
    add_executable(pal4_chapter_host_monster_scene_integration_tests
        ../tests/scene/game_session_monster_scene_integration_tests.cpp)
    target_link_libraries(pal4_chapter_host_monster_scene_integration_tests
        PRIVATE pal4_portable_chapter_host)
    add_test(NAME pal4_chapter_host_monster_scene_integration_contract
        COMMAND pal4_chapter_host_monster_scene_integration_tests)
    add_executable(pal4_portable_surface_motion_tests ../tests/scene/surface_motion_tests.cpp)
    target_link_libraries(pal4_portable_surface_motion_tests PRIVATE pal4_portable_world pal4_portable_actor)
    add_test(NAME pal4_portable_surface_motion_contract COMMAND pal4_portable_surface_motion_tests)
    add_executable(pal4_legacy_base_motion_tests ../tests/core/base_object_motion_tests.cpp objects/base_object_motion.cpp)
    target_include_directories(pal4_legacy_base_motion_tests PRIVATE ..)
    target_compile_features(pal4_legacy_base_motion_tests PRIVATE cxx_std_20)
    target_link_libraries(pal4_legacy_base_motion_tests PRIVATE pal4_portable_movement)
    add_test(NAME pal4_legacy_base_motion_contract COMMAND pal4_legacy_base_motion_tests)
    add_executable(pal4_legacy_player_walk_tests ../tests/scripting/script_player_walk_tests.cpp scripting/script_player_walk.cpp)
    target_include_directories(pal4_legacy_player_walk_tests PRIVATE ..)
    target_compile_features(pal4_legacy_player_walk_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_legacy_player_walk_contract COMMAND pal4_legacy_player_walk_tests)
    add_executable(pal4_portable_atomic_distance_tests ../tests/graphics/atomic_distance_tests.cpp)
    target_link_libraries(pal4_portable_atomic_distance_tests PRIVATE pal4_portable_actor)
    add_test(NAME pal4_portable_atomic_distance_contract COMMAND pal4_portable_atomic_distance_tests)
    add_executable(pal4_legacy_global_settings_tests ../tests/core/global_data_settings_tests.cpp scripting/global_data_settings.cpp)
    target_include_directories(pal4_legacy_global_settings_tests PRIVATE ..)
    target_compile_features(pal4_legacy_global_settings_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_legacy_global_settings_contract COMMAND pal4_legacy_global_settings_tests)
    add_executable(pal4_portable_dialog_text_tests ../tests/ui/dialog_text_tests.cpp)
    target_link_libraries(pal4_portable_dialog_text_tests PRIVATE pal4_portable_script)
    add_test(NAME pal4_portable_dialog_text_contract COMMAND pal4_portable_dialog_text_tests)
    add_executable(pal4_portable_dialog_typewriter_tests ../tests/ui/dialog_typewriter_tests.cpp)
    target_link_libraries(pal4_portable_dialog_typewriter_tests PRIVATE pal4_portable_script)
    add_test(NAME pal4_portable_dialog_typewriter_contract COMMAND pal4_portable_dialog_typewriter_tests)
    add_executable(pal4_portable_ui_sequence_tests ../tests/ui/ui_sequence_tests.cpp)
    target_link_libraries(pal4_portable_ui_sequence_tests PRIVATE pal4_portable_script)
    add_test(NAME pal4_portable_ui_sequence_contract COMMAND pal4_portable_ui_sequence_tests)
    add_executable(pal4_portable_dialog_tests ../tests/ui/dialog_tests.cpp)
    target_link_libraries(pal4_portable_dialog_tests PRIVATE pal4_portable_script pal4_portable_package)
    add_test(NAME pal4_portable_dialog_contract COMMAND pal4_portable_dialog_tests)
    add_executable(pal4_portable_gbk_tests ../tests/core/gbk_tests.cpp)
    target_link_libraries(pal4_portable_gbk_tests PRIVATE pal4_portable_csb)
    add_test(NAME pal4_portable_gbk_contract COMMAND pal4_portable_gbk_tests)
    add_executable(pal4_game_path_tests ../tests/core/game_path_tests.cpp)
    target_link_libraries(pal4_game_path_tests PRIVATE pal4_portable_csb)
    add_test(NAME pal4_game_path_contract COMMAND pal4_game_path_tests)
    add_executable(pal4_rw_material_tests ../tests/scene/rw_material_tests.cpp)
    target_include_directories(pal4_rw_material_tests PRIVATE ..)
    target_compile_features(pal4_rw_material_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_rw_material_contract COMMAND pal4_rw_material_tests)
    add_executable(pal4_portable_sound_3d_tests ../tests/media/sound_3d_tests.cpp)
    target_link_libraries(pal4_portable_sound_3d_tests PRIVATE pal4_portable_sound)
    add_test(NAME pal4_portable_sound_3d_contract COMMAND pal4_portable_sound_3d_tests)
    add_executable(pal4_portable_sound_tests ../tests/media/sound_tests.cpp)
    target_link_libraries(pal4_portable_sound_tests PRIVATE pal4_portable_script)
    add_test(NAME pal4_portable_sound_contract COMMAND pal4_portable_sound_tests)
    add_executable(pal4_portable_time_script_tests ../tests/scripting/time_script_tests.cpp)
    target_link_libraries(pal4_portable_time_script_tests PRIVATE pal4_portable_script pal4_portable_skill_state pal4_portable_arena)
    add_test(NAME pal4_portable_time_script_contract COMMAND pal4_portable_time_script_tests)
    add_executable(pal4_portable_arena_skill_state_tests ../tests/scene/arena_skill_state_tests.cpp)
    target_link_libraries(pal4_portable_arena_skill_state_tests PRIVATE pal4_portable_arena pal4_portable_script)
    add_test(NAME pal4_portable_arena_skill_state_contract COMMAND pal4_portable_arena_skill_state_tests)
    add_executable(pal4_portable_script_module_cache_tests ../tests/scripting/script_module_cache_tests.cpp)
    target_link_libraries(pal4_portable_script_module_cache_tests PRIVATE pal4_portable_script)
    add_test(NAME pal4_portable_script_module_cache_contract COMMAND pal4_portable_script_module_cache_tests)
    add_executable(pal4_legacy_sound_tests ../tests/scripting/script_sound_2d_tests.cpp scripting/script_sound_2d.cpp)
    target_include_directories(pal4_legacy_sound_tests PRIVATE ..)
    target_compile_features(pal4_legacy_sound_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_legacy_sound_contract COMMAND pal4_legacy_sound_tests)
    add_executable(pal4_portable_camera_tracks_tests ../tests/scene/camera_tracks_tests.cpp)
    target_include_directories(pal4_portable_camera_tracks_tests PRIVATE ..)
    target_link_libraries(pal4_portable_camera_tracks_tests PRIVATE pal4_portable_camera_tracks)
    add_test(NAME pal4_portable_camera_tracks_contract COMMAND pal4_portable_camera_tracks_tests)
    add_executable(pal4_portable_actor_playback_tests ../tests/characters/actor_playback_tests.cpp)
    target_include_directories(pal4_portable_actor_playback_tests PRIVATE ..)
    target_link_libraries(pal4_portable_actor_playback_tests PRIVATE pal4_portable_actor pal4_portable_package)
    add_test(NAME pal4_portable_actor_playback_contract COMMAND pal4_portable_actor_playback_tests)
    add_executable(pal4_geometry_queue_order_tests ../tests/graphics/geometry_queue_capture_tests.cpp)
    target_link_libraries(pal4_geometry_queue_order_tests PRIVATE pal4_geometry_queue_order)
    add_test(NAME pal4_geometry_queue_order_contract COMMAND pal4_geometry_queue_order_tests --differential)
    add_executable(pal4_scene_indexed_queue_tests ../tests/graphics/scene_render_queue_tests.cpp)
    target_link_libraries(pal4_scene_indexed_queue_tests PRIVATE pal4_geometry_queue_order)
    add_test(NAME pal4_scene_indexed_queue_contract COMMAND pal4_scene_indexed_queue_tests)
    foreach(contract read_only_bytes_stream texture_pixels)
        add_executable(pal4_${contract}_tests ../tests/core/${contract}_tests.cpp)
        target_include_directories(pal4_${contract}_tests PRIVATE ..)
        target_compile_features(pal4_${contract}_tests PRIVATE cxx_std_20)
        add_test(NAME pal4_${contract}_contract COMMAND pal4_${contract}_tests)
    endforeach()
    add_executable(pal4_frame_worker_tests ../tests/graphics/frame_worker_tests.cpp)
    target_include_directories(pal4_frame_worker_tests PRIVATE ..)
    target_compile_features(pal4_frame_worker_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_frame_worker_contract COMMAND pal4_frame_worker_tests)
    add_test(NAME pal4_frame_worker_serial_contract COMMAND pal4_frame_worker_tests)
    set_tests_properties(pal4_frame_worker_serial_contract PROPERTIES ENVIRONMENT "PAL4_FRAME_WORKERS=0")
    add_executable(pal4_legacy_player_turn_tests ../tests/scripting/script_player_turn_tests.cpp scripting/script_player_turn.cpp)
    target_include_directories(pal4_legacy_player_turn_tests PRIVATE ..)
    target_compile_features(pal4_legacy_player_turn_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_legacy_player_turn_contract COMMAND pal4_legacy_player_turn_tests)
    add_executable(pal4_legacy_player_action_tests ../tests/scripting/script_player_action_tests.cpp scripting/script_player_action.cpp)
    target_include_directories(pal4_legacy_player_action_tests PRIVATE ..)
    target_compile_features(pal4_legacy_player_action_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_legacy_player_action_contract COMMAND pal4_legacy_player_action_tests)
    add_executable(pal4_legacy_npc_hand_effect_tests ../tests/scripting/script_npc_hand_effect_tests.cpp scripting/script_npc_hand_effect.cpp)
    target_include_directories(pal4_legacy_npc_hand_effect_tests PRIVATE ..)
    target_compile_features(pal4_legacy_npc_hand_effect_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_legacy_npc_hand_effect_contract COMMAND pal4_legacy_npc_hand_effect_tests)
    add_executable(pal4_portable_system_ui_tests ../tests/ui/system_ui_tests.cpp)
    add_executable(pal4_portable_game_clock_tests ../tests/core/game_clock_tests.cpp)
    target_link_libraries(pal4_portable_game_clock_tests PRIVATE pal4_portable_script)
    add_test(NAME pal4_portable_game_clock_contract COMMAND pal4_portable_game_clock_tests)
    add_executable(pal4_frame_step_plan_tests ../tests/core/frame_step_plan_tests.cpp)
    add_test(NAME pal4_frame_step_plan_contract COMMAND pal4_frame_step_plan_tests)
    target_link_libraries(pal4_portable_system_ui_tests PRIVATE pal4_portable_script)
    add_test(NAME pal4_portable_system_ui_contract COMMAND pal4_portable_system_ui_tests)
    add_executable(pal4_portable_resource_rotation_tests ../tests/core/resource_rotation_tests.cpp
        resources/game_resource_manager_transform.cpp resources/game_resource_manager_runtime_stub.cpp)
    target_include_directories(pal4_portable_resource_rotation_tests PRIVATE ..)
    target_link_libraries(pal4_portable_resource_rotation_tests PRIVATE pal4_portable_world)
    add_test(NAME pal4_portable_resource_rotation_contract COMMAND pal4_portable_resource_rotation_tests)
    add_executable(pal4_legacy_player_rotation_tests ../tests/scripting/script_player_rotation_tests.cpp scripting/script_player_rotation.cpp)
    target_include_directories(pal4_legacy_player_rotation_tests PRIVATE ..)
    target_compile_features(pal4_legacy_player_rotation_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_legacy_player_rotation_contract COMMAND pal4_legacy_player_rotation_tests)
    add_executable(pal4_legacy_arena_ready_tests ../tests/core/game_arena_ready_handler_tests.cpp
        scene/game_arena_ready_handler.cpp base/uppercase_string_pair.cpp)
    target_include_directories(pal4_legacy_arena_ready_tests PRIVATE ..)
    target_compile_features(pal4_legacy_arena_ready_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_legacy_arena_ready_contract COMMAND pal4_legacy_arena_ready_tests)
    add_executable(pal4_portable_floor_attributes_tests ../tests/scene/floor_attributes_tests.cpp)
    target_include_directories(pal4_portable_floor_attributes_tests PRIVATE ..)
    target_link_libraries(pal4_portable_floor_attributes_tests PRIVATE pal4_portable_world)
    add_test(NAME pal4_portable_floor_attributes_contract COMMAND pal4_portable_floor_attributes_tests)
    add_executable(pal4_legacy_floor_attribute_tests ../tests/scene/pal_floor_attribute_tests.cpp
        scene/pal_floor_attribute.cpp scene/floor_color_tree.cpp base/text_record_array.cpp)
    target_include_directories(pal4_legacy_floor_attribute_tests PRIVATE ..)
    target_compile_features(pal4_legacy_floor_attribute_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_legacy_floor_attribute_contract COMMAND pal4_legacy_floor_attribute_tests)
    add_executable(pal4_legacy_temperature_tests ../tests/core/temperature_manager_tests.cpp effects/temperature_manager.cpp)
    target_include_directories(pal4_legacy_temperature_tests PRIVATE ..)
    target_compile_features(pal4_legacy_temperature_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_legacy_temperature_contract COMMAND pal4_legacy_temperature_tests)
    add_executable(pal4_portable_game_camera_tests ../tests/core/game_camera_tests.cpp)
    target_link_libraries(pal4_portable_game_camera_tests PRIVATE pal4_portable_game_camera pal4_portable_script)
    add_test(NAME pal4_portable_game_camera_contract COMMAND pal4_portable_game_camera_tests)
    add_executable(pal4_portable_csb_tests ../tests/scripting/csb_tests.cpp scripting/script_trace.cpp)
    target_link_libraries(pal4_portable_csb_tests PRIVATE pal4_portable_script pal4_portable_package)
    add_test(NAME pal4_portable_csb_contract COMMAND pal4_portable_csb_tests)
    if(BUILD_TESTING AND NOT CMAKE_CROSSCOMPILING AND PAL4_TEST_SCRIPT_CPK)
        add_test(NAME pal4_q01_opening_original_contract
            COMMAND pal4_portable_csb_tests "${PAL4_TEST_SCRIPT_CPK}" --q01-opening)
    endif()
    add_executable(pal4_portable_package_tests ../tests/core/package_tests.cpp)
    target_link_libraries(pal4_portable_package_tests PRIVATE pal4_portable_package)
    target_link_libraries(pal4_portable_package_tests PRIVATE pal4_package_lzo)
    add_test(NAME pal4_portable_package_contract COMMAND pal4_portable_package_tests)
    add_executable(pal4_portable_scene_events_tests ../tests/scene/scene_events_tests.cpp)
    target_link_libraries(pal4_portable_scene_events_tests PRIVATE pal4_portable_arena pal4_portable_script)
    add_test(NAME pal4_portable_scene_events_contract COMMAND pal4_portable_scene_events_tests)
    add_executable(pal4_portable_arena_tests ../tests/scene/arena_tests.cpp)
    add_executable(pal4_m01_uv_inventory EXCLUDE_FROM_ALL ../../tools/portable/m01_uv_inventory.cpp)
    target_link_libraries(pal4_m01_uv_inventory PRIVATE pal4_portable_arena)
    add_executable(pal4_portable_object_collision_tests ../tests/core/object_collision_tests.cpp)
    target_link_libraries(pal4_portable_object_collision_tests PRIVATE pal4_portable_world)
    add_test(NAME pal4_portable_object_collision_contract COMMAND pal4_portable_object_collision_tests)
    add_executable(pal4_legacy_gob_clump_tests ../tests/scene/gob_sound_config_tests.cpp
        scene/gob_sound_config.cpp scene/gob_clump_adapter.cpp)
    target_include_directories(pal4_legacy_gob_clump_tests PRIVATE ..)
    target_compile_features(pal4_legacy_gob_clump_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_legacy_gob_clump_contract COMMAND pal4_legacy_gob_clump_tests)
    add_executable(pal4_scene_machine_rollback_tests ../tests/scene/scene_machine_rollback_tests.cpp)
    target_link_libraries(pal4_scene_machine_rollback_tests PRIVATE pal4_portable_arena pal4_portable_actor)
    add_test(NAME pal4_scene_machine_rollback_contract COMMAND pal4_scene_machine_rollback_tests)
    add_executable(pal4_machine_move_runtime_tests ../tests/scene/machine_move_runtime_tests.cpp)
    target_link_libraries(pal4_machine_move_runtime_tests PRIVATE pal4_portable_arena)
    add_test(NAME pal4_machine_move_runtime_contract COMMAND pal4_machine_move_runtime_tests)
    add_executable(pal4_machine_control_runtime_tests ../tests/scene/machine_control_runtime_tests.cpp)
    target_link_libraries(pal4_machine_control_runtime_tests PRIVATE pal4_portable_arena)
    add_executable(pal4_machine_active_object_runtime_tests ../tests/scene/machine_active_object_runtime_tests.cpp)
    target_link_libraries(pal4_machine_active_object_runtime_tests PRIVATE pal4_portable_arena)
    add_executable(pal4_machine_camera_runtime_tests ../tests/scene/machine_camera_runtime_tests.cpp)
    target_link_libraries(pal4_machine_camera_runtime_tests PRIVATE pal4_portable_arena)
    add_executable(pal4_machine_script_runtime_tests ../tests/scene/machine_script_runtime_tests.cpp)
    target_link_libraries(pal4_machine_script_runtime_tests PRIVATE pal4_portable_arena)
    add_executable(pal4_machine_quake_runtime_tests ../tests/scene/machine_quake_runtime_tests.cpp)
    target_link_libraries(pal4_machine_quake_runtime_tests PRIVATE pal4_portable_arena)
    add_executable(pal4_machine_start_rollback_runtime_tests ../tests/scene/machine_start_rollback_runtime_tests.cpp)
    target_link_libraries(pal4_machine_start_rollback_runtime_tests PRIVATE pal4_portable_arena)
    add_test(NAME pal4_machine_start_rollback_runtime_contract COMMAND pal4_machine_start_rollback_runtime_tests)
    add_executable(pal4_portable_scene_objects_tests ../tests/scene/scene_objects_tests.cpp)
    add_executable(pal4_legacy_npc_closest_tests ../tests/characters/npc_manager_closest_finder_tests.cpp)
    target_link_libraries(pal4_legacy_npc_closest_tests PRIVATE pal4_portable_arena)
    add_test(NAME pal4_legacy_npc_closest_contract COMMAND pal4_legacy_npc_closest_tests)
    add_executable(pal4_monster_path_restore_tests ../tests/characters/monster_path_restore_tests.cpp)
    target_link_libraries(pal4_monster_path_restore_tests PRIVATE pal4_portable_arena)
    add_test(NAME pal4_monster_path_restore_contract COMMAND pal4_monster_path_restore_tests)
    add_executable(pal4_monster_path_movement_tests ../tests/characters/monster_path_movement_tests.cpp)
    target_link_libraries(pal4_monster_path_movement_tests PRIVATE pal4_portable_arena)
    add_test(NAME pal4_monster_path_movement_contract COMMAND pal4_monster_path_movement_tests)
    add_executable(pal4_monster_path_orientation_tests ../tests/characters/monster_path_orientation_tests.cpp)
    target_link_libraries(pal4_monster_path_orientation_tests PRIVATE pal4_portable_arena)
    add_test(NAME pal4_monster_path_orientation_contract COMMAND pal4_monster_path_orientation_tests)
    add_executable(pal4_gameplay_crt_random_tests ../tests/gameplay/gameplay_crt_random_tests.cpp)
    target_link_libraries(pal4_gameplay_crt_random_tests PRIVATE pal4_gameplay_crt_random)
    add_test(NAME pal4_gameplay_crt_random_contract COMMAND pal4_gameplay_crt_random_tests)
    if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4)
        add_executable(pal4_gameplay_crt_random_original_x86_tests EXCLUDE_FROM_ALL ../tests/gameplay/gameplay_crt_random_original_x86_tests.cpp)
        target_link_libraries(pal4_gameplay_crt_random_original_x86_tests PRIVATE pal4_gameplay_crt_random)
    endif()
    add_executable(pal4_monster_secondary_obstacles_tests ../tests/characters/monster_secondary_obstacles_tests.cpp)
    target_link_libraries(pal4_monster_secondary_obstacles_tests PRIVATE pal4_portable_arena)
    add_test(NAME pal4_monster_secondary_obstacles_contract COMMAND pal4_monster_secondary_obstacles_tests)
    add_executable(pal4_monster_path_behavior_tests ../tests/characters/monster_path_behavior_tests.cpp)
    target_link_libraries(pal4_monster_path_behavior_tests PRIVATE pal4_portable_arena pal4_portable_script)
    add_test(NAME pal4_monster_path_behavior_contract COMMAND pal4_monster_path_behavior_tests)
    add_executable(pal4_scene_pathways_tests ../tests/scene/scene_pathways_tests.cpp)
    target_link_libraries(pal4_scene_pathways_tests PRIVATE pal4_portable_arena)
    add_test(NAME pal4_scene_pathways_contract COMMAND pal4_scene_pathways_tests)
    add_executable(pal4_behavior_helper_physics_tests ../tests/core/behavior_helper_physics_tests.cpp)
    target_link_libraries(pal4_behavior_helper_physics_tests PRIVATE pal4_portable_arena)
    add_test(NAME pal4_behavior_helper_physics_contract COMMAND pal4_behavior_helper_physics_tests)
    add_executable(pal4_portable_monster_behavior_tasks_tests ../tests/characters/monster_behavior_tasks_tests.cpp)
    target_link_libraries(pal4_portable_monster_behavior_tasks_tests PRIVATE pal4_portable_arena)
    add_test(NAME pal4_portable_monster_behavior_tasks_contract COMMAND pal4_portable_monster_behavior_tasks_tests)
    add_executable(pal4_portable_monster_behavior_definition_tests ../tests/characters/monster_behavior_definition_tests.cpp)
    target_link_libraries(pal4_portable_monster_behavior_definition_tests PRIVATE pal4_portable_scene_data)
    add_test(NAME pal4_portable_monster_behavior_definition_contract COMMAND pal4_portable_monster_behavior_definition_tests)
    add_executable(pal4_legacy_monster_fuzzy_tests ../tests/characters/monster_fuzzy_behavior_loader_tests.cpp characters/monster_fuzzy_behavior_loader.cpp)
    target_include_directories(pal4_legacy_monster_fuzzy_tests PRIVATE ..)
    target_compile_features(pal4_legacy_monster_fuzzy_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_legacy_monster_fuzzy_contract COMMAND pal4_legacy_monster_fuzzy_tests)
    add_executable(pal4_portable_scene_monster_instances_tests ../tests/scene/scene_monster_instances_tests.cpp)
    target_link_libraries(pal4_portable_scene_monster_instances_tests PRIVATE pal4_portable_arena)
    add_test(NAME pal4_portable_scene_monster_instances_contract COMMAND pal4_portable_scene_monster_instances_tests)
    add_executable(pal4_portable_monster_scene_runtime_tests ../tests/characters/monster_scene_runtime_tests.cpp)
    target_link_libraries(pal4_portable_monster_scene_runtime_tests PRIVATE pal4_portable_arena)
    add_test(NAME pal4_portable_monster_scene_runtime_contract COMMAND pal4_portable_monster_scene_runtime_tests)
    add_executable(pal4_portable_chapter_monster_scene_owner_tests ../tests/core/monster_scene_owner_tests.cpp)
    target_link_libraries(pal4_portable_chapter_monster_scene_owner_tests PRIVATE pal4_portable_arena pal4_portable_original_database pal4_portable_script)
    add_executable(pal4_portable_combat_stage_entry_tests ../tests/combat/combat_stage_entry_tests.cpp)
    target_link_libraries(pal4_portable_combat_stage_entry_tests PRIVATE pal4_portable_combat_models pal4_ui_xml)
    add_executable(pal4_portable_combat_roster_tests ../tests/combat/combat_roster_tests.cpp)
    target_link_libraries(pal4_portable_combat_roster_tests PRIVATE pal4_portable_combat_models pal4_ui_xml)
    add_executable(pal4_portable_combat_actor_registry_tests ../tests/combat/combat_actor_registry_tests.cpp)
    target_link_libraries(pal4_portable_combat_actor_registry_tests PRIVATE pal4_portable_combat_models)
    add_executable(pal4_portable_combat_model_binding_tests ../tests/combat/combat_model_binding_tests.cpp)
    target_link_libraries(pal4_portable_combat_model_binding_tests PRIVATE pal4_portable_combat_models)
    add_executable(pal4_portable_combat_world_scene_tests ../tests/combat/combat_world_scene_tests.cpp)
    target_link_libraries(pal4_portable_combat_world_scene_tests PRIVATE pal4_portable_combat_models pal4_ui_xml)
    add_executable(pal4_portable_combat_model_lifecycle_tests ../tests/combat/combat_model_lifecycle_tests.cpp)
    target_link_libraries(pal4_portable_combat_model_lifecycle_tests PRIVATE pal4_portable_combat_models)
    add_executable(pal4_portable_combat_player_equipment_tests ../tests/combat/combat_player_equipment_tests.cpp)
    target_link_libraries(pal4_portable_combat_player_equipment_tests PRIVATE pal4_portable_combat_models)
    add_executable(pal4_portable_combat_player_world_tests ../tests/combat/combat_player_world_tests.cpp)
    target_link_libraries(pal4_portable_combat_player_world_tests PRIVATE pal4_portable_combat_models pal4_ui_xml)
    # Original-resource ownership check takes a user-supplied game directory;
    # never register it as a data-free CTest or silently skip absent resources.
    add_executable(pal4_portable_chapter_combat_handoff_tests ../tests/combat/handoff_tests.cpp)
    target_link_libraries(pal4_portable_chapter_combat_handoff_tests PRIVATE pal4_portable_arena pal4_ui_xml)
    add_test(NAME pal4_portable_chapter_combat_handoff_contract COMMAND pal4_portable_chapter_combat_handoff_tests)
    add_executable(pal4_portable_chapter_combat_prepare_settings_tests
        ../tests/combat/prepare_settings_tests.cpp)
    target_link_libraries(pal4_portable_chapter_combat_prepare_settings_tests
        PRIVATE pal4_chapter_combat_prepare_settings)
    add_test(NAME pal4_portable_chapter_combat_prepare_settings_contract
        COMMAND pal4_portable_chapter_combat_prepare_settings_tests)
    foreach(test_source IN ITEMS
        ../tests/combat/runtime_tests.cpp
        ../tests/combat/request_config_tests.cpp
        ../tests/characters/monster_scene_interaction_tests.cpp
        ../tests/gameplay/controller_invincibility_tests.cpp
        ../tests/characters/monster_scene_registration_tests.cpp
        ../tests/characters/active_character_fade_tests.cpp)
        get_filename_component(contract "${test_source}" NAME_WE)
        string(REGEX REPLACE "_tests$" "" contract "${contract}")
        add_executable(pal4_portable_${contract}_tests "${test_source}")
        target_link_libraries(pal4_portable_${contract}_tests PRIVATE pal4_portable_arena pal4_portable_script pal4_ui_xml)
        add_test(NAME pal4_portable_${contract}_contract COMMAND pal4_portable_${contract}_tests)
    endforeach()
    add_executable(pal4_portable_monster_scene_scripts_tests ../tests/characters/monster_scene_scripts_tests.cpp)
    target_link_libraries(pal4_portable_monster_scene_scripts_tests PRIVATE pal4_portable_script)
    add_test(NAME pal4_portable_monster_scene_scripts_contract COMMAND pal4_portable_monster_scene_scripts_tests)
    add_executable(pal4_portable_monster_scene_runtime_composition_tests
        ../tests/characters/monster_scene_runtime_composition_tests.cpp)
    target_link_libraries(pal4_portable_monster_scene_runtime_composition_tests
        PRIVATE pal4_portable_arena)
    add_test(NAME pal4_portable_monster_scene_runtime_composition_contract
        COMMAND pal4_portable_monster_scene_runtime_composition_tests)
    if(TARGET pal4_librw_backend)
        # Requires caller-supplied original gamedata and an offscreen GL context;
        # keep it opt-in instead of registering an asset-dependent CTest.
        add_executable(pal4_portable_monster_script_reentry_tests
            ../tests/characters/monster_script_reentry_tests.cpp)
        target_include_directories(pal4_portable_monster_script_reentry_tests
            PRIVATE ../third_party/librw)
        target_link_libraries(pal4_portable_monster_script_reentry_tests
            PRIVATE pal4_portable_monster_graphics pal4_librw_backend)
    endif()

    # Explicit original-resource integration contract; caller supplies gamedata.
    add_executable(pal4_portable_monster_scene_collision_tests
        ../tests/characters/monster_scene_collision_tests.cpp)
    target_link_libraries(pal4_portable_monster_scene_collision_tests
        PRIVATE pal4_portable_monster_graphics pal4_portable_arena)
    add_executable(pal4_portable_monster_collision_callbacks_tests EXCLUDE_FROM_ALL
        ../tests/characters/monster_collision_callbacks_tests.cpp)
    target_link_libraries(pal4_portable_monster_collision_callbacks_tests PRIVATE
        pal4_portable_monster_graphics pal4_portable_arena pal4_portable_script pal4_portable_original_database)

    # Requires caller-supplied original game data; not a data-free CTest.
    add_executable(pal4_portable_arena_source_loading_tests
        ../tests/scene/arena_source_loading_tests.cpp)
    target_link_libraries(pal4_portable_arena_source_loading_tests PRIVATE pal4_portable_arena)

    add_executable(pal4_portable_scene_npcs_tests ../tests/scene/scene_npcs_tests.cpp)
    target_link_libraries(pal4_portable_scene_npcs_tests PRIVATE pal4_portable_arena)
    add_test(NAME pal4_portable_scene_npcs_contract COMMAND pal4_portable_scene_npcs_tests)
    target_link_libraries(pal4_portable_scene_objects_tests PRIVATE pal4_portable_arena pal4_portable_script)
    add_test(NAME pal4_portable_scene_objects_contract COMMAND pal4_portable_scene_objects_tests)
    add_executable(pal4_legacy_gob_action_tests ../tests/scene/gob_action_tests.cpp scene/gob_action.cpp)
    target_include_directories(pal4_legacy_gob_action_tests PRIVATE ..)
    target_compile_features(pal4_legacy_gob_action_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_legacy_gob_action_contract COMMAND pal4_legacy_gob_action_tests)
    add_executable(pal4_portable_minimap_tests ../tests/ui/minimap_tests.cpp)
    target_link_libraries(pal4_portable_minimap_tests PRIVATE pal4_portable_arena)
    add_test(NAME pal4_portable_minimap_contract COMMAND pal4_portable_minimap_tests)
    target_link_libraries(pal4_portable_arena_tests PRIVATE pal4_portable_arena pal4_portable_script)
    add_test(NAME pal4_portable_arena_contract COMMAND pal4_portable_arena_tests)
    add_executable(pal4_portable_inventory_services_tests ../tests/gameplay/inventory_services_tests.cpp)
    target_link_libraries(pal4_portable_inventory_services_tests PRIVATE pal4_portable_script)
    add_test(NAME pal4_portable_inventory_services_contract COMMAND pal4_portable_inventory_services_tests)
    add_executable(pal4_legacy_inventory_change_tests ../tests/scripting/script_inventory_change_tests.cpp)
    target_include_directories(pal4_legacy_inventory_change_tests PRIVATE ..)
    target_compile_features(pal4_legacy_inventory_change_tests PRIVATE cxx_std_20)
    target_link_libraries(pal4_legacy_inventory_change_tests PRIVATE pal4_portable_script)
    add_test(NAME pal4_legacy_inventory_change_contract COMMAND pal4_legacy_inventory_change_tests)
    add_executable(pal4_portable_inventory_tests ../tests/gameplay/inventory_tests.cpp)
    target_link_libraries(pal4_portable_inventory_tests PRIVATE pal4_portable_script)
    add_test(NAME pal4_portable_inventory_contract COMMAND pal4_portable_inventory_tests)
    add_executable(pal4_original_database_tests ../tests/core/original_database_tests.cpp)
    target_link_libraries(pal4_original_database_tests PRIVATE pal4_portable_script)
    add_test(NAME pal4_original_database_contract COMMAND pal4_original_database_tests)
    add_executable(pal4_original_combat_data_tests ../tests/combat/original_combat_data_tests.cpp)
    target_link_libraries(pal4_original_combat_data_tests PRIVATE pal4_portable_combat_records pal4_portable_arena)
    # Takes original game data; no silent skip or synthetic retail database.
    add_executable(pal4_combat_monster_model_tests ../tests/combat/combat_monster_model_tests.cpp)
    target_link_libraries(pal4_combat_monster_model_tests PRIVATE pal4_portable_combat_models)
    add_executable(pal4_combat_player_model_tests ../tests/combat/combat_player_model_tests.cpp)
    target_link_libraries(pal4_combat_player_model_tests PRIVATE pal4_portable_combat_models)
    add_executable(pal4_combat_live_stats_tests ../tests/combat/combat_live_stats_tests.cpp)
    target_link_libraries(pal4_combat_live_stats_tests PRIVATE pal4_portable_combat_models)
    add_test(NAME pal4_combat_live_stats_contract COMMAND pal4_combat_live_stats_tests)

    add_executable(pal4_story_auto_advance_tests ../tests/core/story_auto_advance_tests.cpp)
    target_include_directories(pal4_story_auto_advance_tests PRIVATE ..)
    target_compile_features(pal4_story_auto_advance_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_story_auto_advance_contract COMMAND pal4_story_auto_advance_tests)

    add_executable(pal4_android_party_debug_tests ../tests/core/android_party_debug_tests.cpp)
    target_link_libraries(pal4_android_party_debug_tests PRIVATE pal4_portable_combat_models)
    add_test(NAME pal4_android_party_debug_contract COMMAND pal4_android_party_debug_tests)

    add_executable(pal4_portable_help_item_tests ../tests/presentation/help_list_item_tests.cpp ../ui/game/help_list_item.cpp)
    target_include_directories(pal4_portable_help_item_tests PRIVATE ..)
    target_compile_features(pal4_portable_help_item_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_portable_help_item_contract COMMAND pal4_portable_help_item_tests)
    add_executable(pal4_original_player_data_tests ../tests/core/original_player_data_tests.cpp)
    target_link_libraries(pal4_original_player_data_tests PRIVATE pal4_portable_placement pal4_portable_script)
    add_test(NAME pal4_original_player_data_contract COMMAND pal4_original_player_data_tests)
    add_executable(pal4_dff_collision_tests ../tests/core/dff_collision_tests.cpp)
    target_link_libraries(pal4_dff_collision_tests PRIVATE pal4_portable_world pal4_portable_package)
    add_test(NAME pal4_dff_collision_contract COMMAND pal4_dff_collision_tests)
    add_executable(pal4_dff_environment_tests ../tests/core/dff_environment_tests.cpp)
    target_link_libraries(pal4_dff_environment_tests PRIVATE pal4_portable_world pal4_portable_scene_data)
    add_test(NAME pal4_dff_environment_contract COMMAND pal4_dff_environment_tests)
    add_executable(pal4_bsp_scene_tests ../tests/scene/bsp_scene_tests.cpp)
    target_link_libraries(pal4_bsp_scene_tests PRIVATE pal4_portable_world pal4_portable_scene_data pal4_portable_package)
    add_test(NAME pal4_bsp_scene_contract COMMAND pal4_bsp_scene_tests)
    add_executable(pal4_original_animation_tests ../tests/characters/original_animation_tests.cpp)
    target_link_libraries(pal4_original_animation_tests PRIVATE pal4_portable_actor pal4_portable_package)
    add_test(NAME pal4_original_animation_contract COMMAND pal4_original_animation_tests)
    add_executable(pal4_original_actor_tests ../tests/characters/original_actor_tests.cpp)
    target_link_libraries(pal4_original_actor_tests PRIVATE pal4_portable_actor pal4_portable_package pal4_portable_scene_data)
    add_test(NAME pal4_original_actor_contract COMMAND pal4_original_actor_tests)
    add_executable(pal4_original_actor_resource_tests ../tests/characters/original_actor_resource_tests.cpp)
    target_link_libraries(pal4_original_actor_resource_tests PRIVATE pal4_portable_arena)
    add_executable(pal4_legacy_inventory_items_tests ../tests/inventory/inventory_item_collection_tests.cpp
        inventory/inventory_item_collection.cpp inventory/inventory_record_memory.cpp inventory/inventory_db_record_codec.cpp)
    target_include_directories(pal4_legacy_inventory_items_tests PRIVATE ..)
    target_compile_features(pal4_legacy_inventory_items_tests PRIVATE cxx_std_20)
    target_link_libraries(pal4_legacy_inventory_items_tests PRIVATE pal4_portable_script)
    add_test(NAME pal4_legacy_inventory_items_contract COMMAND pal4_legacy_inventory_items_tests)
    add_executable(pal4_portable_interaction_hints_tests ../tests/gameplay/interaction_hints_tests.cpp)
    target_link_libraries(pal4_portable_interaction_hints_tests PRIVATE pal4_portable_script pal4_portable_arena)
    add_test(NAME pal4_portable_interaction_hints_contract COMMAND pal4_portable_interaction_hints_tests)
    add_executable(pal4_portable_tutorial_tests ../tests/ui/tutorial_tests.cpp)
    target_link_libraries(pal4_portable_tutorial_tests PRIVATE pal4_portable_script pal4_portable_package)
    add_test(NAME pal4_portable_tutorial_contract COMMAND pal4_portable_tutorial_tests)
    add_executable(pal4_portable_tutorial_flow_tests ../tests/ui/tutorial_flow_tests.cpp)
    target_link_libraries(pal4_portable_tutorial_flow_tests PRIVATE pal4_portable_script)
    add_test(NAME pal4_portable_tutorial_flow_contract COMMAND pal4_portable_tutorial_flow_tests)
    add_executable(pal4_legacy_monster_info_tests ../tests/characters/monster_info_manager_tests.cpp
        characters/monster_info_manager.cpp characters/monster_info_record_read.cpp base/info_name_tree.cpp)
    target_include_directories(pal4_legacy_monster_info_tests PRIVATE ..)
    target_compile_features(pal4_legacy_monster_info_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_legacy_monster_info_contract COMMAND pal4_legacy_monster_info_tests)
    add_executable(pal4_portable_scene_data_tests ../tests/scene/scene_data_tests.cpp)
    add_executable(pal4_portable_effect_document_tests ../tests/graphics/effect_document_tests.cpp)
    add_executable(pal4_portable_effect_geometry_tests ../tests/graphics/effect_geometry_tests.cpp)
    add_executable(pal4_portable_effect_cylinder_tests ../tests/graphics/effect_cylinder_tests.cpp)
    add_executable(pal4_portable_effect_tasks_tests ../tests/graphics/effect_tasks_tests.cpp)
    add_executable(pal4_portable_effect_particle_tests ../tests/graphics/effect_particle_tests.cpp)
    add_executable(pal4_particle_buffer_heap_tests ../tests/graphics/particle_buffer_heap_tests.cpp)
    add_executable(pal4_debug_playback_tests ../tests/core/debug_playback_tests.cpp)
    target_compile_features(pal4_debug_playback_tests PRIVATE cxx_std_20)
    target_include_directories(pal4_debug_playback_tests PRIVATE ..)
    add_test(NAME pal4_debug_playback_contract COMMAND pal4_debug_playback_tests)
    target_compile_features(pal4_particle_buffer_heap_tests PRIVATE cxx_std_20)
    target_include_directories(pal4_particle_buffer_heap_tests PRIVATE ..)
    add_test(NAME pal4_particle_buffer_heap_contract COMMAND pal4_particle_buffer_heap_tests)
    add_executable(pal4_portable_effect_sequence_tests ../tests/graphics/effect_sequence_tests.cpp)
    add_executable(pal4_portable_effect_h065_strip_original ../tests/graphics/effect_h065_strip_original.cpp)
    target_link_libraries(pal4_portable_effect_h065_strip_original PRIVATE pal4_portable_arena)
    add_executable(pal4_portable_effect_playback_tests ../tests/graphics/effect_playback_tests.cpp)
    target_link_libraries(pal4_portable_effect_playback_tests PRIVATE pal4_portable_arena)
    add_test(NAME pal4_portable_effect_playback_contract COMMAND pal4_portable_effect_playback_tests)
    add_executable(pal4_portable_ui_countdown_tests ../tests/scene/ui_countdown_tests.cpp)
    target_link_libraries(pal4_portable_ui_countdown_tests PRIVATE pal4_portable_chapter_host)
    add_test(NAME pal4_portable_ui_countdown_contract COMMAND pal4_portable_ui_countdown_tests)
    add_executable(pal4_portable_effect_nested_task_tests ../tests/graphics/effect_nested_task_tests.cpp)
    target_link_libraries(pal4_portable_effect_nested_task_tests PRIVATE pal4_portable_scene_data)
    add_test(NAME pal4_portable_effect_nested_task_contract COMMAND pal4_portable_effect_nested_task_tests)
    foreach(contract IN ITEMS effect_handle effect_system_create effect_system_active_frame effect_system_group_update)
        add_executable(pal4_legacy_${contract}_tests ../tests/effects/${contract}_tests.cpp)
        target_link_libraries(pal4_legacy_${contract}_tests PRIVATE pal4_portable_scene_data)
        add_test(NAME pal4_legacy_${contract}_contract COMMAND pal4_legacy_${contract}_tests)
    endforeach()
    target_link_libraries(pal4_portable_effect_sequence_tests PRIVATE pal4_portable_scene_data pal4_portable_package)
    add_test(NAME pal4_portable_effect_sequence_contract COMMAND pal4_portable_effect_sequence_tests)
    target_link_libraries(pal4_portable_effect_particle_tests PRIVATE pal4_portable_scene_data pal4_portable_package)
    add_test(NAME pal4_portable_effect_particle_contract COMMAND pal4_portable_effect_particle_tests)
    target_link_libraries(pal4_portable_effect_tasks_tests PRIVATE pal4_portable_scene_data pal4_portable_package)
    add_test(NAME pal4_portable_effect_tasks_contract COMMAND pal4_portable_effect_tasks_tests)
    add_executable(pal4_portable_dds_texture_tests ../tests/graphics/dds_texture_tests.cpp)
    target_link_libraries(pal4_portable_dds_texture_tests PRIVATE pal4_portable_scene_data)
    add_test(NAME pal4_portable_dds_texture_contract COMMAND pal4_portable_dds_texture_tests)
    target_link_libraries(pal4_portable_effect_cylinder_tests PRIVATE pal4_portable_scene_data pal4_portable_package)
    add_test(NAME pal4_portable_effect_cylinder_contract COMMAND pal4_portable_effect_cylinder_tests)
    target_link_libraries(pal4_portable_effect_geometry_tests PRIVATE pal4_portable_scene_data)
    add_test(NAME pal4_portable_effect_geometry_contract COMMAND pal4_portable_effect_geometry_tests)
    target_link_libraries(pal4_portable_effect_document_tests PRIVATE pal4_portable_scene_data pal4_portable_package)
    add_test(NAME pal4_portable_effect_document_contract COMMAND pal4_portable_effect_document_tests)
    target_link_libraries(pal4_portable_scene_data_tests PRIVATE pal4_portable_scene_data pal4_portable_package)
    add_test(NAME pal4_portable_scene_data_contract COMMAND pal4_portable_scene_data_tests)
    add_executable(pal4_portable_scene_tests ../tests/scene/scene_tests.cpp)
    target_link_libraries(pal4_portable_scene_tests PRIVATE pal4_portable_scene)
    add_test(NAME pal4_portable_scene_contract COMMAND pal4_portable_scene_tests)
    add_executable(pal4_portable_actor_tests ../tests/characters/actor_tests.cpp)
    target_link_libraries(pal4_portable_actor_tests PRIVATE pal4_portable_actor)
    add_test(NAME pal4_portable_actor_contract COMMAND pal4_portable_actor_tests)
    add_executable(pal4_portable_role_tests ../tests/gameplay/role_tests.cpp)
    target_link_libraries(pal4_portable_role_tests PRIVATE pal4_portable_actor)
    add_test(NAME pal4_portable_role_contract COMMAND pal4_portable_role_tests)
    set_target_properties(pal4_portable_player_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME pal4_portable_player_contract COMMAND pal4_portable_player_tests)
    add_executable(pal4_portable_modern_gamepad_tests ../tests/gameplay/modern_gamepad_tests.cpp)
    target_link_libraries(pal4_portable_modern_gamepad_tests PRIVATE pal4_portable_placement)
    add_test(NAME pal4_portable_modern_gamepad_contract COMMAND pal4_portable_modern_gamepad_tests)
    set(PAL4_INJECT_REFERENCE_ROOT "" CACHE PATH "Optional pal4_inject source for input equivalence ../tests")
    if(PAL4_INJECT_REFERENCE_ROOT)
        target_sources(pal4_portable_modern_gamepad_tests PRIVATE "${PAL4_INJECT_REFERENCE_ROOT}/src/common/gamepad.cpp")
        target_include_directories(pal4_portable_modern_gamepad_tests PRIVATE "${PAL4_INJECT_REFERENCE_ROOT}/include")
        target_compile_definitions(pal4_portable_modern_gamepad_tests PRIVATE PAL4_GAMEPAD_REFERENCE=1)
    endif()
    add_executable(pal4_portable_free_movement_probe ../../tools/portable/free_movement_probe/main.cpp)
    target_link_libraries(pal4_portable_free_movement_probe PRIVATE pal4_portable_placement pal4_portable_package)
    add_executable(pal4_portable_controller_tests ../tests/gameplay/controller_tests.cpp)
    target_link_libraries(pal4_portable_controller_tests PRIVATE pal4_portable_arena)
    add_test(NAME pal4_portable_controller_contract COMMAND pal4_portable_controller_tests)
    add_executable(pal4_portable_scene_climb_tests ../tests/scene/scene_climb_tests.cpp)
    target_include_directories(pal4_portable_scene_climb_tests PRIVATE ..)
    target_link_libraries(pal4_portable_scene_climb_tests PRIVATE pal4_portable_arena)
    add_test(NAME pal4_portable_scene_climb_contract COMMAND pal4_portable_scene_climb_tests)
    add_executable(pal4_portable_chapter_controller_motion_tests ../tests/core/controller_motion_tests.cpp)
    target_link_libraries(pal4_portable_chapter_controller_motion_tests PRIVATE pal4_portable_chapter_host)
    add_test(NAME pal4_portable_chapter_controller_motion_contract COMMAND pal4_portable_chapter_controller_motion_tests)
    add_executable(pal4_legacy_gob_normal_tests ../tests/scene/gob_normal_tests.cpp scene/gob_normal.cpp scene/gob_normal_script.cpp scene/gob_normal_snapshot.cpp)
    target_include_directories(pal4_legacy_gob_normal_tests PRIVATE ..)
    target_compile_features(pal4_legacy_gob_normal_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_legacy_gob_normal_contract COMMAND pal4_legacy_gob_normal_tests)
    add_executable(pal4_legacy_gob_base_tests ../tests/scene/gob_object_base_tests.cpp)
    target_link_libraries(pal4_legacy_gob_base_tests PRIVATE pal4_portable_arena)
    add_test(NAME pal4_legacy_gob_base_contract COMMAND pal4_legacy_gob_base_tests)
    add_executable(pal4_legacy_event_factory_script_tests ../tests/core/pal_game_object_factory_script_tests.cpp objects/pal_game_object_factory_script.cpp)
    target_include_directories(pal4_legacy_event_factory_script_tests PRIVATE ..)
    target_compile_features(pal4_legacy_event_factory_script_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_legacy_event_factory_script_contract COMMAND pal4_legacy_event_factory_script_tests)
    add_executable(pal4_legacy_effect_selector_tests ../tests/characters/pal_actor_control_effect_selector_tests.cpp)
    target_link_libraries(pal4_legacy_effect_selector_tests PRIVATE pal4_portable_arena)
    add_test(NAME pal4_legacy_effect_selector_contract COMMAND pal4_legacy_effect_selector_tests)
    add_executable(pal4_legacy_interaction_tests ../tests/characters/pal_actor_control_interaction_tests.cpp
        characters/pal_actor_control_dispatch.cpp)
    target_link_libraries(pal4_legacy_interaction_tests PRIVATE pal4_portable_arena)
    add_test(NAME pal4_legacy_interaction_contract COMMAND pal4_legacy_interaction_tests)
    add_executable(pal4_legacy_control_frame_tests ../tests/characters/pal_actor_control_frame_tests.cpp
        characters/pal_actor_control_frame.cpp characters/pal_actor_control_dispatch.cpp
        characters/pal_actor_control_interaction.cpp characters/pal_actor_control_yaw_input.cpp
        characters/pal_actor_control_movement.cpp characters/pal_actor_control_transform.cpp
        characters/pal_actor_control_game_event.cpp characters/pal_actor_control_effect_selector.cpp
        resources/game_section_executor.cpp)
    target_link_libraries(pal4_legacy_control_frame_tests PRIVATE pal4_portable_game_math)
    target_include_directories(pal4_legacy_control_frame_tests PRIVATE ..)
    target_compile_features(pal4_legacy_control_frame_tests PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(pal4_legacy_control_frame_tests PRIVATE /utf-8)
    endif()
    add_test(NAME pal4_legacy_control_frame_contract COMMAND pal4_legacy_control_frame_tests)
    add_executable(pal4_legacy_free_input_tests ../tests/characters/actor_control_free_movement_tests.cpp)
    target_include_directories(pal4_legacy_free_input_tests PRIVATE ..)
    target_link_libraries(pal4_legacy_free_input_tests PRIVATE pal4_portable_actor)
    add_test(NAME pal4_legacy_free_input_contract COMMAND pal4_legacy_free_input_tests)
    add_executable(pal4_legacy_foot_effect_tests ../tests/characters/pal_actor_control_foot_effect_tests.cpp characters/pal_actor_control_foot_effect.cpp)
    target_include_directories(pal4_legacy_foot_effect_tests PRIVATE ..)
    target_link_libraries(pal4_legacy_foot_effect_tests PRIVATE pal4_portable_scene)
    add_test(NAME pal4_legacy_foot_effect_contract COMMAND pal4_legacy_foot_effect_tests)
    add_executable(pal4_portable_scene_collision_tests ../tests/scene/scene_collision_tests.cpp)
    target_link_libraries(pal4_portable_scene_collision_tests PRIVATE pal4_portable_world)
    add_test(NAME pal4_portable_scene_collision_contract COMMAND pal4_portable_scene_collision_tests)
    add_executable(pal4_collision_route_probe_tests ../tests/scene/collision_route_probe_tests.cpp)
    target_link_libraries(pal4_collision_route_probe_tests PRIVATE pal4_portable_world)
    add_test(NAME pal4_collision_route_probe_contract COMMAND pal4_collision_route_probe_tests)
    add_executable(pal4_floor_connectivity_probe_tests ../tests/scene/floor_connectivity_probe_tests.cpp)
    target_link_libraries(pal4_floor_connectivity_probe_tests PRIVATE pal4_portable_world)
    add_test(NAME pal4_floor_connectivity_probe_contract COMMAND pal4_floor_connectivity_probe_tests)
    add_executable(pal4_legacy_scene_collision_tests ../tests/core/config_composite_collision_tests.cpp)
    target_include_directories(pal4_legacy_scene_collision_tests PRIVATE ..)
    target_link_libraries(pal4_legacy_scene_collision_tests PRIVATE pal4_portable_world)
    add_test(NAME pal4_legacy_scene_collision_contract COMMAND pal4_legacy_scene_collision_tests)
    add_executable(pal4_portable_world_tests ../tests/scene/world_tests.cpp)
    target_include_directories(pal4_portable_world_tests PRIVATE ..)
    target_link_libraries(pal4_portable_world_tests PRIVATE pal4_portable_actor)
    target_link_libraries(pal4_portable_world_tests PRIVATE pal4_portable_world)
    add_test(NAME pal4_portable_world_contract COMMAND pal4_portable_world_tests)
    add_executable(pal4_legacy_vector_movement_tests ../tests/characters/actor_control_discrete_movement_tests.cpp
        characters/actor_control_discrete_movement.cpp resources/game_resource_manager_transform.cpp
        resources/game_resource_manager_runtime_stub.cpp)
    target_include_directories(pal4_legacy_vector_movement_tests PRIVATE ..)
    target_compile_features(pal4_legacy_vector_movement_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_legacy_vector_movement_contract COMMAND pal4_legacy_vector_movement_tests)
    add_executable(pal4_portable_movement_tests ../tests/gameplay/movement_tests.cpp)
    target_link_libraries(pal4_portable_movement_tests PRIVATE pal4_portable_movement)
    add_test(NAME pal4_portable_movement_contract COMMAND pal4_portable_movement_tests)
    add_executable(pal4_portable_script_tests ../tests/scripting/script_tests.cpp)
    target_link_libraries(pal4_portable_script_tests PRIVATE pal4_portable_script)
    add_test(NAME pal4_portable_script_contract COMMAND pal4_portable_script_tests)
    add_executable(pal4_portable_script_stack_tests ../tests/scripting/script_stack_tests.cpp)
    add_executable(pal4_portable_script_immediate_tests ../tests/scripting/script_immediate_tests.cpp)
    target_link_libraries(pal4_portable_script_immediate_tests PRIVATE pal4_portable_script)
    add_test(NAME pal4_portable_script_immediate_contract COMMAND pal4_portable_script_immediate_tests)
    target_link_libraries(pal4_portable_script_stack_tests PRIVATE pal4_portable_script)
    add_test(NAME pal4_portable_script_stack_contract COMMAND pal4_portable_script_stack_tests)
    add_executable(pal4_portable_screen_effect_tests ../tests/graphics/screen_effect_tests.cpp)
    target_link_libraries(pal4_portable_screen_effect_tests PRIVATE pal4_portable_script)
    add_test(NAME pal4_portable_screen_effect_contract COMMAND pal4_portable_screen_effect_tests)
    add_executable(pal4_legacy_fade_tests ../tests/effects/effect_render_parameters_tests.cpp effects/effect_render_parameters.cpp)
    target_include_directories(pal4_legacy_fade_tests PRIVATE ..)
    target_compile_features(pal4_legacy_fade_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_legacy_fade_contract COMMAND pal4_legacy_fade_tests)
    add_executable(pal4_legacy_screen_effect_tests ../tests/effects/pal_screen_effect_tests.cpp
        effects/pal_screen_effect.cpp effects/effect_render_parameters.cpp effects/preterit_effect.cpp)
    target_include_directories(pal4_legacy_screen_effect_tests PRIVATE ..)
    target_compile_features(pal4_legacy_screen_effect_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_legacy_screen_effect_contract COMMAND pal4_legacy_screen_effect_tests)
    add_executable(pal4_portable_media_tests ../tests/media/media_tests.cpp)
    target_link_libraries(pal4_portable_media_tests PRIVATE pal4_portable_script)
    add_test(NAME pal4_portable_media_contract COMMAND pal4_portable_media_tests)
    add_executable(pal4_media_byte_transfer_tests ../tests/media/media_byte_transfer_tests.cpp)
    target_link_libraries(pal4_media_byte_transfer_tests PRIVATE pal4_portable_script)
    add_test(NAME pal4_media_byte_transfer_contract COMMAND pal4_media_byte_transfer_tests)
    add_executable(pal4_portable_settings_tests ../tests/saves/settings_tests.cpp)
    target_link_libraries(pal4_portable_settings_tests PRIVATE pal4_portable_script)
    add_test(NAME pal4_portable_settings_contract COMMAND pal4_portable_settings_tests)
    add_executable(pal4_legacy_movie_flag_tests ../tests/scripting/script_global_callbacks_tests.cpp scripting/script_global_callbacks.cpp)
    target_include_directories(pal4_legacy_movie_flag_tests PRIVATE ..)
    target_compile_features(pal4_legacy_movie_flag_tests PRIVATE cxx_std_20)
    add_test(NAME pal4_legacy_movie_flag_contract COMMAND pal4_legacy_movie_flag_tests)
endif()

# 原基础对象成员：跨平台身份解析，不使用宿主指针截断。
target_sources(pal4_portable_arena PRIVATE objects/base_object_lifecycle.cpp
    objects/base_object_member_runtime.cpp events/dname_node_event_record.cpp
    characters/borrowed_actor_base_members.cpp)
target_link_libraries(pal4_portable_arena PUBLIC pal4_portable_string_buffer)
if(BUILD_TESTING)
    add_executable(pal4_story_choice_tests ../tests/ui/story_choice_tests.cpp)
    target_link_libraries(pal4_story_choice_tests PRIVATE pal4_portable_script pal4_portable_combat_request)
    add_test(NAME pal4_story_choice_contract COMMAND pal4_story_choice_tests)
    add_executable(pal4_chapter_world_map_original_contract EXCLUDE_FROM_ALL
        ../tests/scene/world_map_original_contract.cpp)
    target_link_libraries(pal4_chapter_world_map_original_contract PRIVATE
        pal4_portable_chapter_host pal4_portable_script pal4_portable_package)
    add_executable(pal4_scene_obstacle_original_contract EXCLUDE_FROM_ALL
        ../tests/scene/scene_obstacle_original_contract.cpp)
    target_link_libraries(pal4_scene_obstacle_original_contract PRIVATE
        pal4_portable_scene_data pal4_portable_package)
    add_executable(pal4_portable_battle_state_tests ../tests/combat/battle_state_tests.cpp
        combat/combat_actor_status.cpp)
    target_include_directories(pal4_portable_battle_state_tests PRIVATE ..)
    target_link_libraries(pal4_portable_battle_state_tests PRIVATE pal4_portable_battle)
    add_test(NAME pal4_portable_battle_state_contract COMMAND pal4_portable_battle_state_tests)
    add_executable(pal4_base_object_members_tests ../tests/core/base_object_members_tests.cpp)
    target_link_libraries(pal4_base_object_members_tests PRIVATE pal4_portable_arena pal4_portable_scene_data)
    add_test(NAME pal4_base_object_members_contract COMMAND pal4_base_object_members_tests)
    add_executable(pal4_legacy_monster_construction_tests ../tests/characters/monster_behavior_manager_tests.cpp
        characters/monster_behavior_manager.cpp characters/monster_behavior_cleanup.cpp characters/monster_pursuit_entry.cpp characters/monster_behavior_pursuit_stub.cpp
        characters/monster_behavior_manager_target.cpp characters/monster_interaction_processor.cpp
        characters/monster_action_dispatcher.cpp characters/monster_pursuit_collision_speed_stub.cpp)
    target_link_libraries(pal4_legacy_monster_construction_tests PRIVATE pal4_portable_arena pal4_portable_scene_data)
    add_test(NAME pal4_legacy_monster_construction_contract COMMAND pal4_legacy_monster_construction_tests)
    add_executable(pal4_portable_combat_translation_catalog_tests
        ../tests/combat/combat_translation_catalog_tests.cpp)
    target_link_libraries(pal4_portable_combat_translation_catalog_tests PRIVATE pal4_portable_combat pal4_package_lzo)
    add_test(NAME pal4_portable_combat_translation_catalog_contract
        COMMAND pal4_portable_combat_translation_catalog_tests)
    add_executable(pal4_portable_combat_system_start_tests
        ../tests/combat/combat_system_start_tests.cpp)
    target_link_libraries(pal4_portable_combat_system_start_tests PRIVATE pal4_portable_combat)
    add_test(NAME pal4_portable_combat_system_start_contract
        COMMAND pal4_portable_combat_system_start_tests)
    add_executable(pal4_portable_combat_system_service_tests
        ../tests/combat/combat_system_service_tests.cpp)
    target_link_libraries(pal4_portable_combat_system_service_tests PRIVATE pal4_portable_combat)
    add_test(NAME pal4_portable_combat_system_service_contract
        COMMAND pal4_portable_combat_system_service_tests)
    add_executable(pal4_portable_combat_state_lifecycle_tests
        ../tests/combat/combat_state_lifecycle_tests.cpp
        session/pal_game_iv_components.cpp)
    target_link_libraries(pal4_portable_combat_state_lifecycle_tests PRIVATE pal4_portable_combat)
    add_test(NAME pal4_portable_combat_state_lifecycle_contract
        COMMAND pal4_portable_combat_state_lifecycle_tests)
    add_executable(pal4_portable_combat_world_resources_tests
        ../tests/combat/combat_world_resources_tests.cpp)
    target_link_libraries(pal4_portable_combat_world_resources_tests PRIVATE pal4_portable_combat)
    add_test(NAME pal4_portable_combat_world_resources_contract
        COMMAND pal4_portable_combat_world_resources_tests)
    add_executable(pal4_portable_combat_runtime_owner_header_tests
        ../tests/combat/combat_runtime_owner_header_tests.cpp)
    target_link_libraries(pal4_portable_combat_runtime_owner_header_tests
        PRIVATE pal4_portable_combat)
    add_test(NAME pal4_portable_combat_runtime_owner_header_contract
        COMMAND pal4_portable_combat_runtime_owner_header_tests)
    add_executable(pal4_portable_combat_runtime_owner_tests
        ../tests/combat/combat_runtime_owner_tests.cpp)
    target_link_libraries(pal4_portable_combat_runtime_owner_tests
        PRIVATE pal4_portable_combat)
    add_test(NAME pal4_portable_combat_runtime_owner_contract
        COMMAND pal4_portable_combat_runtime_owner_tests)
    add_executable(pal4_portable_combat_actor_start_tests ../tests/combat/combat_actor_start_tests.cpp)
    target_link_libraries(pal4_portable_combat_actor_start_tests PRIVATE pal4_portable_combat_models pal4_ui_xml)
    # Resource contract: invoke with the user's original gamedata directory,
    # like the other Combat model contracts; it has no asset-free test mode.
    add_executable(pal4_portable_chapter_state_registry_tests ../tests/core/state_registry_tests.cpp)
    target_link_libraries(pal4_portable_chapter_state_registry_tests PRIVATE pal4_portable_combat)
    add_test(NAME pal4_portable_chapter_state_registry_contract COMMAND pal4_portable_chapter_state_registry_tests)
    add_executable(pal4_portable_combat_numeric_damage_tests
        ../tests/combat/combat_numeric_damage_application_tests.cpp)
    target_link_libraries(pal4_portable_combat_numeric_damage_tests
        PRIVATE pal4_portable_combat)
    add_test(NAME pal4_portable_combat_numeric_damage_contract
        COMMAND pal4_portable_combat_numeric_damage_tests)
    add_executable(pal4_portable_combat_formula_catalog_tests
        ../tests/combat/combat_formula_catalog_tests.cpp)
    target_link_libraries(pal4_portable_combat_formula_catalog_tests
        PRIVATE pal4_portable_combat)
    add_test(NAME pal4_portable_combat_formula_catalog_contract
        COMMAND pal4_portable_combat_formula_catalog_tests)
endif()

# 原脚本对象入口连接已拥有的实际GOM容器。
target_sources(pal4_portable_arena PRIVATE scripting/script_object.cpp)

# 原怪物注册定义由现代容器拥有，沿用原工厂调用/任务提交核心。
target_sources(pal4_portable_arena PRIVATE characters/monster_behavior_factory_registration.cpp)
if(BUILD_TESTING)
    add_executable(pal4_legacy_script_object_tests ../tests/scripting/script_object_tests.cpp)
    target_link_libraries(pal4_legacy_script_object_tests PRIVATE pal4_portable_arena)
    add_test(NAME pal4_legacy_script_object_contract COMMAND pal4_legacy_script_object_tests)
endif()

target_link_libraries(pal4_portable_package PUBLIC pal4_portable_profile)

if(BUILD_TESTING)
    add_executable(pal4_frame_profile_tests ../tests/core/frame_profile_tests.cpp)
    add_executable(pal4_diagnostic_snapshots_tests ../tests/core/diagnostic_snapshots_tests.cpp)
    target_link_libraries(pal4_diagnostic_snapshots_tests PRIVATE pal4_portable_profile)
    add_test(NAME pal4_diagnostic_snapshots_contract COMMAND pal4_diagnostic_snapshots_tests)
    add_executable(pal4_script_diagnostic_tests ../tests/scripting/script_diagnostic_tests.cpp)
    target_link_libraries(pal4_script_diagnostic_tests PRIVATE pal4_portable_csb)
    add_test(NAME pal4_script_diagnostic_contract COMMAND pal4_script_diagnostic_tests)
    target_link_libraries(pal4_frame_profile_tests PRIVATE pal4_portable_profile)
    add_test(NAME pal4_frame_profile_contract COMMAND pal4_frame_profile_tests)
endif()

if(BUILD_TESTING AND TARGET pal4_profile_server)
    target_link_libraries(pal4_profile_server PUBLIC Threads::Threads)
    add_executable(pal4_profile_server_tests ../tests/core/profile_server_tests.cpp)
    target_link_libraries(pal4_profile_server_tests PRIVATE pal4_profile_server)
    add_test(NAME pal4_profile_server_contract COMMAND pal4_profile_server_tests)
endif()

if(BUILD_TESTING)
    add_executable(pal4_async_diagnostics_tests ../tests/core/async_diagnostics_tests.cpp)
    target_link_libraries(pal4_async_diagnostics_tests PRIVATE pal4_portable_profile)
    add_test(NAME pal4_async_diagnostics_contract COMMAND pal4_async_diagnostics_tests)
endif()

if(BUILD_TESTING)
    add_executable(pal4_save_archive_tests ../tests/saves/game_save_archive_buffer_native_tests.cpp)
    target_link_libraries(pal4_save_archive_tests PRIVATE pal4_save_archive)
    add_test(NAME pal4_save_archive_contract COMMAND pal4_save_archive_tests)
    add_executable(pal4_slot_publication_tests ../tests/saves/slot_publication_tests.cpp saves/slot_publication.cpp)
    target_compile_features(pal4_slot_publication_tests PRIVATE cxx_std_20)
    target_include_directories(pal4_slot_publication_tests PRIVATE ..)
    add_test(NAME pal4_slot_publication_contract COMMAND pal4_slot_publication_tests)
    add_executable(pal4_game_data_persistence_tests ../tests/session/game_data_persistence_tests.cpp
        session/game_data_persistence.cpp session/game_system_data.cpp)
    target_link_libraries(pal4_game_data_persistence_tests PRIVATE pal4_portable_saves)
    add_test(NAME pal4_game_data_persistence_contract COMMAND pal4_game_data_persistence_tests)
    add_executable(pal4_game_data_state_tests ../tests/core/game_data_state_tests.cpp)
    target_link_libraries(pal4_game_data_state_tests PRIVATE pal4_portable_script)
    add_test(NAME pal4_game_data_state_contract COMMAND pal4_game_data_state_tests)
    add_executable(pal4_game_data_save_tests ../tests/saves/game_data_save_tests.cpp)
    target_link_libraries(pal4_game_data_save_tests PRIVATE pal4_portable_saves)
    add_test(NAME pal4_game_data_save_contract COMMAND pal4_game_data_save_tests)
    add_executable(pal4_save_catalog_tests ../tests/saves/save_catalog_tests.cpp)
    target_link_libraries(pal4_save_catalog_tests PRIVATE pal4_portable_saves pal4_portable_csb)
    add_test(NAME pal4_save_catalog_contract COMMAND pal4_save_catalog_tests)
endif()

option(PAL4_PORTABLE_OPENAL "Build the optional native spatial audio backend" OFF)
if(PAL4_PORTABLE_OPENAL)
    include(../media/audio/OpenALSound.cmake)
    pal4_configure_openal_sound()
endif()

add_library(pal4_portable_camera_game STATIC scene/camera_render_pass.cpp
    scene/camera_render_geometry.cpp scene/camera_resource_helpers.cpp)
target_include_directories(pal4_portable_camera_game PUBLIC ..)
target_compile_features(pal4_portable_camera_game PUBLIC cxx_std_20)
target_compile_options(pal4_portable_camera_game PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Werror;-ffp-contract=off>)
set_target_properties(pal4_portable_camera_game PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(pal4_portable_shadow_resource_policy STATIC resources/game_resource_manager_shadow.cpp
    resources/game_resource_manager_camera.cpp)
target_include_directories(pal4_portable_shadow_resource_policy PUBLIC ..)
target_compile_features(pal4_portable_shadow_resource_policy PUBLIC cxx_std_20)
target_compile_options(pal4_portable_shadow_resource_policy PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Werror;-ffp-contract=off>)
set_target_properties(pal4_portable_shadow_resource_policy PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(pal4_portable_shadow_flags STATIC effects/shadow_hook_names.cpp effects/shadow_atomic_flags.cpp
    scene/clump_manager.cpp base/text_file_scanner.cpp scene/camera_visibility_callbacks.cpp)
target_include_directories(pal4_portable_shadow_flags PUBLIC .. PRIVATE ..)
target_link_libraries(pal4_portable_shadow_flags PRIVATE pal4_portable_world pal4_portable_camera_game)
target_compile_features(pal4_portable_shadow_flags PUBLIC cxx_std_20)
target_compile_options(pal4_portable_shadow_flags PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Werror;-ffp-contract=off>)
set_target_properties(pal4_portable_shadow_flags PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(pal4_portable_actor_shadow_mask STATIC characters/actor_shadow_mask.cpp)
add_library(pal4_portable_actor_shadow_binding STATIC characters/actor_shadow_binding.cpp)
target_include_directories(pal4_portable_actor_shadow_binding PUBLIC .. PRIVATE ..)
target_link_libraries(pal4_portable_actor_shadow_binding PRIVATE pal4_portable_actor_shadow_mask
    pal4_portable_shadow_resource_policy pal4_portable_resource_frame_policy pal4_portable_profile)
target_link_libraries(pal4_portable_actor_shadow_mask PRIVATE pal4_portable_profile)
target_compile_features(pal4_portable_actor_shadow_binding PUBLIC cxx_std_20)
target_compile_options(pal4_portable_actor_shadow_binding PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall;-Wextra;-Werror;-ffp-contract=off>
    $<$<CXX_COMPILER_ID:MSVC>:/W4;/WX;/fp:strict>)
set_target_properties(pal4_portable_actor_shadow_binding PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_portable_shadow_projection STATIC effects/shadow_projection.cpp scene/camera_collision_render.cpp)
target_include_directories(pal4_portable_shadow_projection PUBLIC .. ..)
target_compile_features(pal4_portable_shadow_projection PUBLIC cxx_std_20)
set_target_properties(pal4_portable_shadow_projection PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_librw_shadow_projection_math STATIC ../render/librw/shadow_projection_math.cpp)
if(TARGET pal4_librw_device)
    target_sources(pal4_librw_device PRIVATE ../render/librw/shadow_projection_pass.cpp)
    target_link_libraries(pal4_librw_device PRIVATE pal4_librw_shadow_projection_math)
endif()
target_include_directories(pal4_librw_shadow_projection_math PUBLIC ..)
target_include_directories(pal4_librw_shadow_projection_math SYSTEM PRIVATE ../third_party/librw ../third_party/librw/src)
target_link_libraries(pal4_librw_shadow_projection_math PUBLIC pal4_portable_shadow_projection PRIVATE librw pal4_rw_math_compat)
target_compile_features(pal4_librw_shadow_projection_math PUBLIC cxx_std_20)
foreach(projection_target IN ITEMS pal4_portable_shadow_projection pal4_librw_shadow_projection_math)
    target_compile_options(${projection_target} PRIVATE
        $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall;-Wextra;-Werror;-ffp-contract=off>
        $<$<CXX_COMPILER_ID:MSVC>:/W4;/WX;/fp:strict>)
endforeach()
set_target_properties(pal4_librw_shadow_projection_math PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(pal4_portable_actor_shadow_mask PUBLIC ..)
target_link_libraries(pal4_portable_actor_shadow_mask PRIVATE pal4_portable_shadow_flags pal4_portable_actor)
target_link_libraries(pal4_portable_arena PRIVATE pal4_portable_actor_shadow_binding pal4_portable_shadow_flags)
target_compile_features(pal4_portable_actor_shadow_mask PUBLIC cxx_std_20)
target_compile_options(pal4_portable_actor_shadow_mask PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Werror;-ffp-contract=off>)
set_target_properties(pal4_portable_actor_shadow_mask PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Shared game effect rotation; distinct from action-system RotateTask.
target_sources(pal4_portable_scene_data PRIVATE effects/effect_rotate_task.cpp effects/effect_rotate_task_config.cpp effects/effect_rotate_task_animation.cpp effects/cylinder_task_slot_resolver.cpp
    tasks/start_camera_task.cpp tasks/stop_camera_task.cpp tasks/revolute_task.cpp tasks/wobble_task.cpp
    effects/portable_effect_camera_object.cpp effects/effect_camera_object.cpp effects/effect_camera_queue.cpp
    scene/camera_task_slot_resolver.cpp effects/effect_camera_configuration.cpp
    effects/effect_camera_lifecycle.cpp effects/effect_camera_properties.cpp
    effects/effect_camera_transform_updater.cpp effects/effect_camera_rotation_basis.cpp
    effects/effect_camera_position.cpp effects/effect_camera_constraints.cpp)

if(TARGET pal4_librw_device)
    target_link_libraries(pal4_librw_device PRIVATE pal4_portable_scene_data pal4_portable_game_math)
endif()

# Nested EffectObject adapter delegates original game lifecycle/task algorithms.
target_sources(pal4_portable_scene_data PRIVATE effects/effect_nested.cpp
    effects/effect_object.cpp effects/effect_object_configuration.cpp
    effects/effect_object_control.cpp effects/effect_object_update.cpp
    effects/effect_object_playback_facet.cpp effects/effect_object_transform_facets.cpp
    effects/effect_object_revolute_frame.cpp effects/effect_object_aim_facet.cpp effects/effect_object_task_slot_resolver.cpp
    effects/effect_object_queue.cpp effects/effect_object_render.cpp
    tasks/play_effect_task.cpp tasks/stop_effect_task.cpp tasks/stop_effect_task_config.cpp
    events/message_task.cpp events/message_task_string.cpp)

# Original-format Inventory persistence uses typed portable owners and the same
# game serializers as PC; it does not link the x86 native pointer adapters.
add_library(pal4_portable_inventory_save STATIC inventory/inventory_save.cpp
    inventory/inventory_archive.cpp inventory/inventory_slot_array.cpp
    base/collection_slot_group_codec.cpp inventory/inventory_condition_record.cpp
    session/game_data_equipment_attribute_codec.cpp inventory/inventory_item_archive.cpp
    inventory/inventory_item_collection.cpp inventory/inventory_db_record_codec.cpp
    inventory/inventory_record_memory.cpp)
target_link_libraries(pal4_portable_inventory_save PUBLIC pal4_portable_script
    pal4_portable_placement pal4_save_archive)
target_compile_features(pal4_portable_inventory_save PUBLIC cxx_std_20)
set_target_properties(pal4_portable_inventory_save PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(BUILD_TESTING)
    add_executable(pal4_portable_inventory_save_tests ../tests/gameplay/inventory_save_tests.cpp)
    target_link_libraries(pal4_portable_inventory_save_tests PRIVATE
        pal4_portable_inventory_save pal4_portable_saves pal4_portable_original_database)
    add_test(NAME pal4_portable_inventory_save_contract COMMAND pal4_portable_inventory_save_tests)
endif()

# Full original-format P_MGR section, using value-owned portable player state.
add_library(pal4_player_manager_metadata_save STATIC
    characters/player_manager_metadata_save.cpp characters/player_manager_navigation_save.cpp
    characters/player_manager_save.cpp characters/player_manager_owned_state_restore.cpp
    characters/player_manager_equipment_restore.cpp
    characters/player_save_document_serializer.cpp
    characters/native_player_equipment_save_text.cpp
    session/host_server_data_codec.cpp base/collection_slot_operations.cpp)
target_link_libraries(pal4_player_manager_metadata_save PUBLIC pal4_portable_actor
    pal4_portable_placement pal4_save_archive)
target_include_directories(pal4_player_manager_metadata_save PUBLIC ..)
target_compile_features(pal4_player_manager_metadata_save PUBLIC cxx_std_20)
set_target_properties(pal4_player_manager_metadata_save PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_options(pal4_player_manager_metadata_save PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall;-Wextra;-Werror;-ffp-contract=off>
    $<$<CXX_COMPILER_ID:MSVC>:/W4;/WX;/fp:strict>)

if(BUILD_TESTING)
    add_executable(pal4_player_manager_save_tests ../tests/gameplay/player_manager_save_tests.cpp)
    target_link_libraries(pal4_player_manager_save_tests PRIVATE
        pal4_player_manager_metadata_save pal4_portable_inventory_save
        pal4_portable_saves pal4_portable_original_database)
    add_test(NAME pal4_player_manager_save_contract COMMAND pal4_player_manager_save_tests)
endif()

add_library(pal4_portable_save_snapshot STATIC saves/game_save_snapshot.cpp saves/slot_publication.cpp)
target_sources(pal4_portable_actor PRIVATE characters/actor_control_save_restore.cpp
    characters/pal_actor_control_config_initializer.cpp characters/pal_actor_control_blend_tail_config.cpp)
target_include_directories(pal4_portable_save_snapshot PUBLIC ..)
target_compile_features(pal4_portable_save_snapshot PUBLIC cxx_std_20)
target_link_libraries(pal4_portable_save_snapshot PUBLIC pal4_portable_saves
    pal4_portable_inventory_save pal4_player_manager_metadata_save)
set_target_properties(pal4_portable_save_snapshot PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_executable(pal4_game_save_snapshot_contract EXCLUDE_FROM_ALL ../tests/saves/game_save_snapshot_tests.cpp)
target_link_libraries(pal4_game_save_snapshot_contract PRIVATE pal4_portable_save_snapshot
    pal4_portable_original_database pal4_portable_arena)
if(BUILD_TESTING AND NOT CMAKE_CROSSCOMPILING)
    add_executable(pal4_switch_scene_fixtures EXCLUDE_FROM_ALL
        ../ports/switch/dev_launcher/bench/scene_fixtures.cpp)
    target_link_libraries(pal4_switch_scene_fixtures PRIVATE
        pal4_portable_save_snapshot pal4_portable_original_database pal4_portable_arena)
    add_executable(pal4_switch_story_cameras EXCLUDE_FROM_ALL
        ../ports/switch/dev_launcher/bench/story_trial_tests.cpp)
    target_compile_definitions(pal4_switch_story_cameras PRIVATE PAL4_TEST_STORY_CAMERAS=1)
    target_include_directories(pal4_switch_story_cameras PRIVATE ..)
    target_link_libraries(pal4_switch_story_cameras PRIVATE pal4_portable_camera_tracks pal4_portable_package)
endif()
target_sources(pal4_portable_chapter_host PRIVATE session/save_apply.cpp saves/save_camera_restore.cpp)
target_link_libraries(pal4_portable_chapter_host PRIVATE pal4_portable_save_snapshot)

target_sources(pal4_portable_chapter_host PRIVATE session/save_load.cpp characters/player_actor_control_save_restore.cpp
    session/system_state.cpp session/save.cpp saves/game_save_writer.cpp)

# Combat's actual MatFX and render lifecycle providers, separate from the
# lower-level librw device/backend so no gameplay dependency enters the driver.
add_library(pal4_combat_matfx_session STATIC combat/combat_matfx_session.cpp combat/recovered_combat_entries.cpp)
target_include_directories(pal4_combat_matfx_session PUBLIC .. ..)
target_compile_features(pal4_combat_matfx_session PUBLIC cxx_std_20)
set_target_properties(pal4_combat_matfx_session PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_combat_matfx_session PUBLIC pal4_portable_combat)
if(TARGET pal4_librw_backend)
    add_library(pal4_librw_combat_matfx STATIC ../render/librw/combat_matfx_backend.cpp)
    target_compile_features(pal4_librw_combat_matfx PUBLIC cxx_std_20)
    target_include_directories(pal4_librw_combat_matfx PUBLIC ..)
    set_target_properties(pal4_librw_combat_matfx PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_link_libraries(pal4_librw_combat_matfx PUBLIC pal4_combat_matfx_session pal4_librw_backend pal4_portable_game_camera pal4_portable_actor)
endif()
add_library(pal4_chapter_combat_render_platform STATIC combat/render_platform.cpp)
target_compile_features(pal4_chapter_combat_render_platform PUBLIC cxx_std_20)
target_include_directories(pal4_chapter_combat_render_platform PUBLIC .. ..)
set_target_properties(pal4_chapter_combat_render_platform PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_chapter_combat_render_platform PUBLIC pal4_combat_scene_render pal4_combat_start_owner)

# Canonical System configuration and frame bytes share one live object image.
add_library(pal4_chapter_combat_system_owner STATIC combat/system_owner.cpp
    combat/combat_system_lifecycle.cpp combat/combat_system_config_init.cpp)
target_compile_features(pal4_chapter_combat_system_owner PUBLIC cxx_std_20)
target_include_directories(pal4_chapter_combat_system_owner PUBLIC .. ..)
set_target_properties(pal4_chapter_combat_system_owner PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_chapter_combat_system_owner PUBLIC pal4_portable_combat)
add_executable(pal4_chapter_combat_system_owner_tests EXCLUDE_FROM_ALL ../tests/combat/system_owner_tests.cpp)
target_link_libraries(pal4_chapter_combat_system_owner_tests PRIVATE pal4_chapter_combat_system_owner
    pal4_portable_chapter_host)
if(BUILD_TESTING)
    set_target_properties(pal4_chapter_combat_system_owner_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME pal4_chapter_combat_system_owner_contract COMMAND pal4_chapter_combat_system_owner_tests)
endif()

add_library(pal4_event_subscription_set STATIC scripting/event_subscription_set.cpp)
target_compile_features(pal4_event_subscription_set PUBLIC cxx_std_20)
target_include_directories(pal4_event_subscription_set PUBLIC ..)
set_target_properties(pal4_event_subscription_set PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(pal4_chapter_combat_cold_owner STATIC combat/cold_owner.cpp
    combat/combat_console_event_subscriptions.cpp)
target_compile_features(pal4_chapter_combat_cold_owner PUBLIC cxx_std_20)
target_include_directories(pal4_chapter_combat_cold_owner PUBLIC .. ..)
set_target_properties(pal4_chapter_combat_cold_owner PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_chapter_combat_cold_owner PUBLIC pal4_chapter_combat_system_owner
    pal4_combat_matfx_session pal4_portable_event_router pal4_event_subscription_set)
add_executable(pal4_chapter_combat_cold_owner_contract EXCLUDE_FROM_ALL ../tests/combat/cold_owner_tests.cpp)
target_link_libraries(pal4_chapter_combat_cold_owner_contract PRIVATE pal4_chapter_combat_cold_owner)

# Shared SDL-family host services use the same console image and queue as
# the combat cold owner; keep the executable composition outside this library.
add_library(pal4_combat_system_ui STATIC combat/combat_system_ui.cpp)
target_compile_features(pal4_combat_system_ui PUBLIC cxx_std_20)
target_include_directories(pal4_combat_system_ui PUBLIC ..)
set_target_properties(pal4_combat_system_ui PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_chapter_combat_host_services STATIC session/combat_host_services.cpp
    combat/combat_console_lifecycle.cpp)
target_compile_features(pal4_chapter_combat_host_services PUBLIC cxx_std_20)
target_include_directories(pal4_chapter_combat_host_services PUBLIC session)
set_target_properties(pal4_chapter_combat_host_services PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_chapter_combat_host_services PUBLIC
    pal4_chapter_combat_cold_owner pal4_portable_chapter_host pal4_combat_system_ui
    pal4_combat_scene_render pal4_portable_feedback)
add_executable(pal4_chapter_combat_host_services_contract EXCLUDE_FROM_ALL
    ../tests/combat/host_services_tests.cpp)
target_link_libraries(pal4_chapter_combat_host_services_contract PRIVATE pal4_chapter_combat_host_services)

add_executable(pal4_combat_entry_rollback_contract EXCLUDE_FROM_ALL
    ../tests/combat/combat_state_lifecycle_tests.cpp session/pal_game_iv_components.cpp)
target_link_libraries(pal4_combat_entry_rollback_contract PRIVATE pal4_portable_combat)

add_executable(pal4_game_camera_host_contract EXCLUDE_FROM_ALL ../tests/core/game_camera_tests.cpp)
target_link_libraries(pal4_game_camera_host_contract PRIVATE pal4_portable_game_camera pal4_portable_script)

add_executable(pal4_combat_camera_host_contract EXCLUDE_FROM_ALL ../tests/combat/combat_camera_provider_tests.cpp)
target_link_libraries(pal4_combat_camera_host_contract PRIVATE pal4_portable_game_camera pal4_portable_script)

add_library(pal4_combat_command_selection STATIC combat/combat_command_selection.cpp
    combat/combat_action_console_window_actions.cpp
    combat/combat_extended_event_dispatcher.cpp combat/combat_command_playback.cpp)

add_library(pal4_actor_facet_event_record STATIC characters/actor_facet_event_record.cpp)
target_compile_features(pal4_actor_facet_event_record PUBLIC cxx_std_20)
target_include_directories(pal4_actor_facet_event_record PUBLIC ..)
set_target_properties(pal4_actor_facet_event_record PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_features(pal4_combat_command_selection PUBLIC cxx_std_20)
target_include_directories(pal4_combat_command_selection PUBLIC .. ..)
set_target_properties(pal4_combat_command_selection PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_combat_command_selection PUBLIC
    pal4_portable_combat_models pal4_portable_event_router pal4_actor_facet_event_record)
add_library(pal4_combat_target_command_owner STATIC combat/combat_target_command_owner.cpp
    combat/combat_action_dispatcher.cpp)
target_compile_features(pal4_combat_target_command_owner PUBLIC cxx_std_20)
target_include_directories(pal4_combat_target_command_owner PUBLIC .. ..)
set_target_properties(pal4_combat_target_command_owner PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_combat_target_command_owner PUBLIC
    pal4_combat_command_selection pal4_combat_scene_render PRIVATE pal4_combat_skill_execution)

add_library(pal4_script_task_queue STATIC scripting/script_task_queue.cpp scripting/script_task_base.cpp)
target_compile_features(pal4_script_task_queue PUBLIC cxx_std_20)
target_include_directories(pal4_script_task_queue PUBLIC ..)
set_target_properties(pal4_script_task_queue PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_combat_task_queue STATIC combat/combat_task_queue.cpp
    characters/actor_manager_player_child_ownership.cpp)
target_compile_features(pal4_combat_task_queue PUBLIC cxx_std_20)
target_include_directories(pal4_combat_task_queue PUBLIC .. ..)
set_target_properties(pal4_combat_task_queue PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_combat_task_queue PUBLIC pal4_portable_combat_models
    pal4_portable_combat pal4_portable_script pal4_script_task_queue)
add_executable(pal4_combat_task_queue_contract EXCLUDE_FROM_ALL ../tests/combat/combat_task_queue_tests.cpp)
target_link_libraries(pal4_combat_task_queue_contract PRIVATE pal4_combat_task_queue)
add_executable(pal4_combat_actor_start_contract EXCLUDE_FROM_ALL ../tests/combat/combat_actor_start_tests.cpp)
target_link_libraries(pal4_combat_actor_start_contract PRIVATE
    pal4_combat_attack_actions pal4_ui_xml)

add_library(pal4_combat_cast_sequence STATIC combat/cast_magic_sequence_transition.cpp combat/combat_ready_target_scan.cpp)
target_include_directories(pal4_combat_cast_sequence PUBLIC ..)
target_compile_features(pal4_combat_cast_sequence PUBLIC cxx_std_20)
set_target_properties(pal4_combat_cast_sequence PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_combat_attack_actions STATIC combat/combat_attack_actions.cpp
    combat/combat_defend_sequence_task.cpp combat/combat_defend_status_child_task.cpp
    combat/combat_flee_sequence_task.cpp
    combat/combat_stunt_sequence_transition.cpp
    combat/combat_use_property_sequence_action.cpp
    combat/quick_attack_task_start.cpp combat/quick_attack_transition.cpp combat/combat_end_action_task.cpp
    combat/combat_action_factory.cpp combat/check_protect_task.cpp combat/check_protect_children.cpp
    combat/start_attack_task.cpp scripting/script_actor_event_processor.cpp
    combat/start_attack_task_start.cpp characters/actor_direction_tasks.cpp
    tasks/run_task.cpp combat/physical_attack_task.cpp
    combat/physical_attack_child_task.cpp combat/physical_attack_task_start.cpp
    combat/physical_attack_transition.cpp combat/end_attack_task.cpp
    combat/end_attack_transition.cpp combat/end_attack_child_task.cpp tasks/joint_attack_task.cpp
    combat/combat_effect_slot.cpp
    characters/actor_manager_scale_metrics.cpp
    tasks/gom_task_container.cpp tasks/gom_task_base.cpp)
target_compile_features(pal4_combat_attack_actions PUBLIC cxx_std_20)
target_link_libraries(pal4_combat_attack_actions PUBLIC pal4_combat_cast_sequence)
target_include_directories(pal4_combat_attack_actions PUBLIC .. ..)
set_target_properties(pal4_combat_attack_actions PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_combat_attack_actions PUBLIC pal4_combat_skill_execution
    pal4_combat_task_queue pal4_combat_target_command_owner pal4_combat_message_runtime
    pal4_combat_message_action_owner pal4_combat_normal_attack_processor)
add_executable(pal4_combat_command_selection_contract EXCLUDE_FROM_ALL ../tests/combat/combat_command_selection_tests.cpp)
target_link_libraries(pal4_combat_command_selection_contract PRIVATE pal4_combat_command_selection)
add_executable(pal4_combat_command_router_contract EXCLUDE_FROM_ALL ../tests/combat/combat_command_router_tests.cpp)
target_link_libraries(pal4_combat_command_router_contract PRIVATE pal4_portable_event_router)

# Ordinary Scene and the full world-frame adapter share the same live phase
# consumers rather than maintaining a second player/NPC/monster render path.
target_sources(pal4_portable_chapter_host PRIVATE scene/world_frame_phases.cpp)
target_sources(pal4_portable_chapter_host PRIVATE scene/world_frame_context.cpp)

add_library(pal4_chapter_combat_game_stats STATIC combat/game_stats.cpp
    combat/combat_game_event_handler.cpp combat/combat_game_event_callbacks.cpp
    combat/combat_game_event_iterations.cpp combat/combat_script_event_handlers.cpp)
target_compile_features(pal4_chapter_combat_game_stats PUBLIC cxx_std_20)
target_include_directories(pal4_chapter_combat_game_stats PUBLIC .. ..)
set_target_properties(pal4_chapter_combat_game_stats PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_chapter_combat_game_stats PUBLIC
    pal4_chapter_combat_system_owner pal4_portable_combat_records pal4_portable_event_router)
add_executable(pal4_chapter_combat_game_stats_contract EXCLUDE_FROM_ALL ../tests/combat/game_stats_tests.cpp)
target_link_libraries(pal4_chapter_combat_game_stats_contract PRIVATE pal4_chapter_combat_game_stats)

add_library(pal4_chapter_combat_timed_events STATIC combat/timed_events.cpp scripting/timed_callback_owner.cpp)
target_compile_features(pal4_chapter_combat_timed_events PUBLIC cxx_std_20)
target_include_directories(pal4_chapter_combat_timed_events PUBLIC .. ..)
set_target_properties(pal4_chapter_combat_timed_events PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_chapter_combat_timed_events PUBLIC pal4_chapter_combat_system_owner pal4_portable_script)
add_executable(pal4_chapter_combat_timed_events_contract EXCLUDE_FROM_ALL ../tests/combat/timed_events_tests.cpp)
target_link_libraries(pal4_chapter_combat_timed_events_contract PRIVATE pal4_chapter_combat_timed_events)

target_link_libraries(pal4_portable_combat_models PUBLIC pal4_chapter_combat_system_owner)
add_executable(pal4_chapter_combat_manager_identity_contract EXCLUDE_FROM_ALL ../tests/combat/manager_identity_tests.cpp)
target_link_libraries(pal4_chapter_combat_manager_identity_contract PRIVATE
    pal4_portable_combat_models pal4_chapter_combat_system_owner)

add_library(pal4_chapter_combat_start_preparation STATIC combat/start_preparation.cpp
    combat/combat_system_start_collections.cpp)
target_compile_features(pal4_chapter_combat_start_preparation PUBLIC cxx_std_20)
target_include_directories(pal4_chapter_combat_start_preparation PUBLIC .. ..)
set_target_properties(pal4_chapter_combat_start_preparation PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_chapter_combat_start_preparation PUBLIC
    pal4_chapter_combat_timed_events pal4_chapter_combat_game_stats pal4_portable_combat_models
    pal4_script_task_queue)
add_executable(pal4_chapter_combat_start_preparation_contract EXCLUDE_FROM_ALL
    ../tests/combat/start_preparation_tests.cpp)
target_link_libraries(pal4_chapter_combat_start_preparation_contract PRIVATE
    pal4_chapter_combat_start_preparation)

add_library(pal4_chapter_combat_stats_actors STATIC combat/stats_actors.cpp)
target_compile_features(pal4_chapter_combat_stats_actors PUBLIC cxx_std_20)
target_include_directories(pal4_chapter_combat_stats_actors PUBLIC .. ..)
set_target_properties(pal4_chapter_combat_stats_actors PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_chapter_combat_stats_actors PUBLIC
    pal4_chapter_combat_game_stats pal4_combat_start_owner pal4_combat_skill_execution
    pal4_actor_facet_event_record)
add_executable(pal4_chapter_combat_stats_actors_contract EXCLUDE_FROM_ALL
    ../tests/combat/stats_actors_tests.cpp)
target_link_libraries(pal4_chapter_combat_stats_actors_contract PRIVATE
    pal4_chapter_combat_stats_actors pal4_combat_reaction_owner pal4_ui_xml)

add_library(pal4_combat_message_runtime STATIC combat/combat_process_message_task.cpp
    combat/combat_action_task_operations.cpp)
target_compile_features(pal4_combat_message_runtime PUBLIC cxx_std_20)
target_include_directories(pal4_combat_message_runtime PUBLIC ..)
set_target_properties(pal4_combat_message_runtime PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_combat_message_runtime PUBLIC pal4_event_subscription_set)
add_library(pal4_combat_message_action_owner STATIC combat/combat_message_action_owner.cpp)
target_compile_features(pal4_combat_message_action_owner PUBLIC cxx_std_20)
target_include_directories(pal4_combat_message_action_owner PUBLIC .. ..)
set_target_properties(pal4_combat_message_action_owner PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_combat_message_action_owner PUBLIC
    pal4_combat_message_runtime pal4_portable_combat_models)
target_link_libraries(pal4_combat_reaction_owner_contract PRIVATE pal4_combat_message_action_owner)

add_library(pal4_combat_animation_command_owner STATIC combat/combat_animation_command_owner.cpp
    combat/combat_animation_command_processor.cpp)
target_compile_features(pal4_combat_animation_command_owner PUBLIC cxx_std_20)
target_include_directories(pal4_combat_animation_command_owner PUBLIC .. ..)
set_target_properties(pal4_combat_animation_command_owner PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_combat_animation_command_owner PUBLIC
    pal4_portable_combat_models pal4_portable_scene_data pal4_portable_event_router)
add_executable(pal4_combat_effect_message_owner_contract EXCLUDE_FROM_ALL ../tests/combat/combat_effect_message_owner_tests.cpp)
target_link_libraries(pal4_combat_effect_message_owner_contract PRIVATE pal4_combat_animation_command_owner)

target_sources(pal4_portable_chapter_host PRIVATE combat/end_services.cpp
    scene/world_frame_runtime.cpp)
target_link_libraries(pal4_portable_chapter_host PUBLIC pal4_chapter_combat_system_owner)
add_executable(pal4_chapter_scene_music_original_contract EXCLUDE_FROM_ALL ../tests/scene/scene_music_original_tests.cpp)
target_link_libraries(pal4_chapter_scene_music_original_contract PRIVATE pal4_portable_script)

add_library(pal4_chapter_ui_frame_manager STATIC ../ui/session/ui_frame_manager.cpp
    ../ui/session/ui_event_tree.cpp ../ui/game/ui_event_tree.cpp
    ../ui/session/combat_role_click.cpp combat/combat_role_state_callbacks.cpp
    scripting/event_handler_array.cpp scripting/global_key_down_handler.cpp)
target_compile_features(pal4_chapter_ui_frame_manager PUBLIC cxx_std_20)
target_include_directories(pal4_chapter_ui_frame_manager PUBLIC .. ../ui/session)
set_target_properties(pal4_chapter_ui_frame_manager PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_chapter_ui_frame_manager PUBLIC pal4_chapter_combat_timed_events)
add_executable(pal4_chapter_ui_frame_manager_contract EXCLUDE_FROM_ALL ../tests/ui/ui_frame_manager_tests.cpp)
target_link_libraries(pal4_chapter_ui_frame_manager_contract PRIVATE pal4_chapter_ui_frame_manager)
add_library(pal4_combat_console_events STATIC combat/combat_console_event_processor.cpp
    combat/combat_console_result.cpp)
target_compile_features(pal4_combat_console_events PUBLIC cxx_std_20)
target_include_directories(pal4_combat_console_events PUBLIC ..)
set_target_properties(pal4_combat_console_events PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_chapter_ui_frame_manager_contract PRIVATE pal4_combat_console_events)

add_library(pal4_combat_fatal_tasks STATIC combat/combat_fatal_sequence_task.cpp combat/combat_fatal_child_creation.cpp)
target_include_directories(pal4_combat_fatal_tasks PUBLIC ..)
target_compile_features(pal4_combat_fatal_tasks PUBLIC cxx_std_20)
set_target_properties(pal4_combat_fatal_tasks PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_combat_miss_actions STATIC combat/combat_miss_actions.cpp
    combat/final_hit_task.cpp
    combat/combat_miss_sequence_task.cpp combat/combat_result_child_tasks.cpp
    combat/victory_action_child_task.cpp combat/victory_action_task.cpp
    combat/combat_wounded_action_factory.cpp combat/combat_wounded_sequence_start.cpp
    combat/combat_fend_off_sequence_task.cpp)
target_compile_features(pal4_combat_miss_actions PUBLIC cxx_std_20)
target_include_directories(pal4_combat_miss_actions PUBLIC .. ..)
set_target_properties(pal4_combat_miss_actions PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_combat_miss_actions PUBLIC pal4_combat_attack_actions pal4_combat_reaction_owner
    pal4_combat_actor_effect_owner pal4_combat_fatal_tasks)
target_link_libraries(pal4_combat_reaction_owner_contract PRIVATE pal4_combat_miss_actions)

add_library(pal4_combat_normal_attack_probability STATIC combat/combat_normal_attack_probability.cpp)
target_compile_features(pal4_combat_normal_attack_probability PUBLIC cxx_std_20)
target_include_directories(pal4_combat_normal_attack_probability PUBLIC .. ..)
set_target_properties(pal4_combat_normal_attack_probability PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_combat_normal_attack_probability PUBLIC pal4_combat_skill_execution)
add_library(pal4_combat_normal_attack_processor STATIC combat/combat_normal_attack_processor.cpp
    combat/combat_script_task_operations.cpp)
target_compile_features(pal4_combat_normal_attack_processor PUBLIC cxx_std_20)
target_include_directories(pal4_combat_normal_attack_processor PUBLIC .. ..)
set_target_properties(pal4_combat_normal_attack_processor PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_combat_normal_attack_processor PUBLIC pal4_combat_start_owner pal4_portable_sound)
add_library(pal4_combat_normal_attack_effects STATIC combat/combat_normal_attack_effects.cpp
    combat/normal_attack_effects.cpp)
target_compile_features(pal4_combat_normal_attack_effects PUBLIC cxx_std_20)
target_include_directories(pal4_combat_normal_attack_effects PUBLIC .. ..)
set_target_properties(pal4_combat_normal_attack_effects PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_combat_normal_attack_effects PUBLIC
    pal4_combat_normal_attack_probability pal4_combat_normal_attack_processor pal4_combat_actor_attack_events)
add_library(pal4_combat_physical_services STATIC combat/combat_physical_services.cpp)
target_compile_features(pal4_combat_physical_services PUBLIC cxx_std_20)
target_include_directories(pal4_combat_physical_services PUBLIC .. ..)
set_target_properties(pal4_combat_physical_services PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_combat_physical_services PUBLIC pal4_combat_attack_actions
    pal4_combat_normal_attack_effects pal4_combat_animation_command_owner)
add_library(pal4_combat_fend_off_services STATIC combat/combat_fend_off_services.cpp)
target_compile_features(pal4_combat_fend_off_services PUBLIC cxx_std_20)
target_include_directories(pal4_combat_fend_off_services PUBLIC .. ..)
set_target_properties(pal4_combat_fend_off_services PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_combat_fend_off_services PUBLIC pal4_combat_physical_services pal4_combat_miss_actions)
add_library(pal4_combat_actor_start_factory STATIC combat/combat_actor_start_factory.cpp
    combat/combat_actor_start_motion.cpp combat/combat_player_source_preparation.cpp characters/actor_manager_effect_setup.cpp
    characters/actor_manager_combat_actor_motion.cpp characters/actor_manager_player_scene_transition.cpp
    characters/actor_manager_float_clamp.cpp)
target_compile_features(pal4_combat_actor_start_factory PUBLIC cxx_std_20)
target_include_directories(pal4_combat_actor_start_factory PUBLIC .. ..)
set_target_properties(pal4_combat_actor_start_factory PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_combat_actor_start_factory PUBLIC pal4_combat_start_owner)
target_link_libraries(pal4_combat_reaction_owner_contract PRIVATE pal4_combat_actor_start_factory)
add_library(pal4_combat_actor_effect_owner STATIC combat/combat_actor_effect_owner.cpp
    characters/actor_manager_effect_attachment.cpp)
target_compile_features(pal4_combat_actor_effect_owner PUBLIC cxx_std_20)
target_include_directories(pal4_combat_actor_effect_owner PUBLIC .. ..)
set_target_properties(pal4_combat_actor_effect_owner PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_combat_actor_effect_owner PUBLIC pal4_portable_combat_models
    pal4_portable_scene_data pal4_actor_facet_event_record)
add_library(pal4_combat_dead_task_domain STATIC combat/combat_dead_task_domain.cpp
    combat/combat_actor_death_lifecycle.cpp combat/combat_death_state_reset.cpp
    combat/combat_dead_sequence_task.cpp combat/combat_wounded_death_factory.cpp
    combat/dead_effect_task.cpp tasks/fade_off_task.cpp)
target_compile_features(pal4_combat_dead_task_domain PUBLIC cxx_std_20)
target_include_directories(pal4_combat_dead_task_domain PUBLIC .. ..)
set_target_properties(pal4_combat_dead_task_domain PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_combat_dead_task_domain PUBLIC pal4_combat_miss_actions pal4_chapter_combat_stats_actors pal4_combat_fatal_tasks)
target_sources(pal4_combat_actor_start_contract PRIVATE ../tests/combat/combat_quick_dead_fixture.cpp)
target_link_libraries(pal4_combat_actor_start_contract PRIVATE pal4_combat_dead_task_domain)
if(TARGET pal4_portable_combat_actor_start_tests)
    target_sources(pal4_portable_combat_actor_start_tests PRIVATE ../tests/combat/combat_quick_dead_fixture.cpp)
    target_link_libraries(pal4_portable_combat_actor_start_tests PRIVATE pal4_combat_dead_task_domain)
endif()
add_library(pal4_chapter_combat_roster_retirement STATIC combat/roster_retirement.cpp
    characters/actor_manager_effect_cleanup.cpp)
target_compile_features(pal4_chapter_combat_roster_retirement PUBLIC cxx_std_20)
target_include_directories(pal4_chapter_combat_roster_retirement PUBLIC .. ..)
set_target_properties(pal4_chapter_combat_roster_retirement PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_chapter_combat_roster_retirement PUBLIC pal4_combat_start_owner)
add_library(pal4_chapter_combat_roster_retirement_original STATIC combat/roster_retirement_original.cpp)
target_link_libraries(pal4_chapter_combat_roster_retirement_original PUBLIC
    pal4_chapter_combat_roster_retirement pal4_combat_actor_start_factory pal4_combat_actor_effect_owner)
set_target_properties(pal4_chapter_combat_roster_retirement_original PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_sources(pal4_combat_actor_start_contract PRIVATE ../tests/combat/combat_normal_attack_probability_tests.cpp)
target_sources(pal4_combat_actor_start_contract PRIVATE ../tests/combat/combat_death_event_fixture.cpp
    ../tests/combat/combat_joint_event_fixture.cpp ../tests/combat/combat_normal_attack_effects_tests.cpp
    ../tests/combat/combat_primary_state_transition_tests.cpp)
add_library(pal4_combat_joint_events STATIC combat/combat_joint_event_owner.cpp
    characters/actor_manager_player_capture_chance.cpp)
add_library(pal4_combat_action_controller STATIC ../app/combat/combat_action_controller.cpp
    combat/combat_action_console_window.cpp combat/combat_action_console_window_events.cpp)
target_link_libraries(pal4_combat_action_controller PUBLIC pal4_combat_joint_events
    pal4_combat_command_selection PRIVATE pal4_event_subscription_set pal4_combat_target_command_owner)
set_target_properties(pal4_combat_action_controller PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(TARGET pal4_portable_combat_actor_registry_tests)
    target_link_libraries(pal4_portable_combat_actor_registry_tests PRIVATE pal4_combat_action_controller)
endif()
target_link_libraries(pal4_combat_joint_events PUBLIC pal4_portable_combat_models pal4_portable_event_router)
set_target_properties(pal4_combat_joint_events PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_combat_attack_actions PUBLIC pal4_combat_joint_events)
target_link_libraries(pal4_chapter_combat_stats_actors PUBLIC pal4_combat_joint_events)
target_link_libraries(pal4_combat_skill_execution PUBLIC pal4_combat_actor_effect_owner)
add_library(pal4_dialog_settings_portable STATIC effects/dialog_manager_lifecycle.cpp
    effects/dialog_manager_settings.cpp saves/native_dialog_settings_snapshot.cpp
    saves/native_dialog_settings_file_reader.cpp
    saves/native_dialog_settings_file_writer.cpp)
target_compile_features(pal4_dialog_settings_portable PUBLIC cxx_std_20)
target_include_directories(pal4_dialog_settings_portable PUBLIC ..)
target_link_libraries(pal4_dialog_settings_portable PUBLIC pal4_binary_xml pal4_portable_actor)
add_library(pal4_chapter_global_state STATIC scene/application_global_state.cpp
    session/settings_tree_runtime.cpp resources/game_config_initializer.cpp effects/dialog_manager_data.cpp)
target_include_directories(pal4_chapter_global_state PUBLIC .. ..)
target_compile_features(pal4_chapter_global_state PUBLIC cxx_std_20)
target_link_libraries(pal4_chapter_global_state PUBLIC pal4_dialog_settings_portable)
set_target_properties(pal4_chapter_global_state PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_sources(pal4_portable_chapter_host PRIVATE session/story_synchronizer.cpp)
add_executable(pal4_chapter_application_states_contract EXCLUDE_FROM_ALL ../tests/scene/application_states_tests.cpp)
target_link_libraries(pal4_chapter_application_states_contract PRIVATE pal4_chapter_game_over_state)
target_link_libraries(pal4_chapter_application_states_contract PRIVATE pal4_portable_chapter_host pal4_chapter_combat_prepare_settings)
target_link_libraries(pal4_portable_chapter_host PRIVATE pal4_chapter_global_state)
set_target_properties(pal4_dialog_settings_portable PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_executable(pal4_dialog_settings_portable_contract EXCLUDE_FROM_ALL ../tests/ui/dialog_settings_portable_contract.cpp)
target_link_libraries(pal4_dialog_settings_portable_contract PRIVATE pal4_dialog_settings_portable pal4_portable_inventory_save)
add_library(pal4_chapter_combat_death_exit_services STATIC combat/death_exit_services.cpp)
target_link_libraries(pal4_chapter_combat_death_exit_services PUBLIC pal4_combat_action_end
    pal4_chapter_combat_roster_retirement_original pal4_dialog_settings_portable)
set_target_properties(pal4_chapter_combat_death_exit_services PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Turn dispatch consumes the same actor/event owners as action execution. Keep
# it separate from model storage to avoid a model -> action -> model cycle.
add_library(pal4_combat_actor_turn_services STATIC combat/combat_actor_turn_services.cpp combat/combat_actor_turn_state.cpp
    characters/actor_manager_combat_event.cpp characters/actor_manager_facet_action_events.cpp)
target_link_libraries(pal4_combat_actor_turn_services PUBLIC
    pal4_combat_start_owner pal4_combat_attack_actions pal4_combat_actor_start_factory pal4_combat_dead_task_domain)
set_target_properties(pal4_combat_actor_turn_services PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(pal4_combat_actor_data_events STATIC characters/actor_manager_data_events.cpp
    combat/combat_extended_actor_callbacks.cpp)
target_include_directories(pal4_combat_actor_data_events PUBLIC ..)
target_compile_features(pal4_combat_actor_data_events PUBLIC cxx_std_20)
set_target_properties(pal4_combat_actor_data_events PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_timer_queue_tasks STATIC tasks/timer_queue_task.cpp tasks/timer_queue_entry.cpp)
target_include_directories(pal4_timer_queue_tasks PUBLIC ..)
target_compile_features(pal4_timer_queue_tasks PUBLIC cxx_std_20)
set_target_properties(pal4_timer_queue_tasks PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_chapter_combat_timed_events PUBLIC pal4_timer_queue_tasks)
target_link_libraries(pal4_portable_chapter_host PRIVATE pal4_chapter_combat_timed_events pal4_timer_queue_tasks)
add_library(pal4_combat_actor_renderables STATIC combat/combat_actor_renderables.cpp characters/actor_manager.cpp)
target_link_libraries(pal4_combat_actor_renderables PUBLIC pal4_portable_combat_models pal4_portable_feedback)
set_target_properties(pal4_combat_actor_renderables PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_combat_actor_frame STATIC combat/combat_actor_frame_update.cpp
    combat/combat_actor_frame_stage.cpp combat/combat_actor_frame_runtime.cpp characters/actor_instance_animation.cpp)
target_link_libraries(pal4_combat_actor_frame PUBLIC pal4_combat_scene_render pal4_combat_actor_renderables)
set_target_properties(pal4_combat_actor_frame PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_chapter_combat_model_lifecycle STATIC combat/model_lifecycle.cpp)
target_link_libraries(pal4_chapter_combat_model_lifecycle PUBLIC pal4_combat_scene_render
    pal4_chapter_combat_system_owner)
set_target_properties(pal4_chapter_combat_model_lifecycle PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_ui_text_image_activities STATIC ../ui/game/native_ui_text_image_activities.cpp
    ../ui/game/jigsaw_window_result.cpp base/preview_text_codec.cpp)
target_link_libraries(pal4_ui_text_image_activities PUBLIC pal4_portable_feedback)
set_target_properties(pal4_ui_text_image_activities PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_combat_monster_ai STATIC combat/combat_ai_catalog.cpp combat/combat_ai_decision.cpp
    combat/combat_ai_actions.cpp combat/combat_monster_turn_state.cpp combat/combat_monster_ready_owner.cpp
    session/game_data_value_record.cpp characters/ai_action_target_catalog.cpp
    characters/ai_action_animation.cpp characters/ai_team_state_classifier.cpp
    characters/ai_enemy_state_classifier.cpp characters/ai_action_task.cpp
    characters/ai_direct_action.cpp characters/ai_action_candidate_pool.cpp characters/ai_target_weight_selector.cpp
    characters/ai_action_pipeline.cpp characters/ai_skill_record_candidate_selector.cpp
    characters/ai_collected_skill_candidate_selector.cpp
    characters/ai_fixed_skill_action.cpp characters/ai_skill_action.cpp characters/ai_action_target_selection.cpp)
target_link_libraries(pal4_combat_monster_ai PUBLIC pal4_combat_actor_turn_services
    pal4_combat_actor_data_events pal4_portable_combat_records pal4_portable_script)
set_target_properties(pal4_combat_monster_ai PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_combat_player_writeback STATIC combat/combat_player_writeback.cpp
    characters/actor_manager_player_collection.cpp)
target_link_libraries(pal4_combat_player_writeback PUBLIC pal4_combat_skill_execution pal4_portable_placement)
set_target_properties(pal4_combat_player_writeback PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_combat_property_terminal STATIC combat/combat_property_terminal.cpp
    combat/combat_property_actor_events.cpp combat/combat_property_record_image.cpp combat/combat_property_action_child.cpp
    combat/combat_property_live_services.cpp combat/combat_property_effect_events.cpp combat/combat_property_live_child.cpp
    session/game_data_property_registry.cpp combat/use_property_task.cpp characters/property_action_task.cpp
    combat/cast_property_action_task.cpp characters/property_action_callbacks.cpp combat/throw_property_action_task.cpp
    combat/throw_property_task.cpp combat/combat_effect_action_callbacks.cpp)
target_link_libraries(pal4_combat_property_terminal PUBLIC pal4_combat_skill_execution
    pal4_combat_actor_attack_events pal4_chapter_combat_stats_actors pal4_event_subscription_set
    pal4_combat_actor_effect_owner pal4_combat_animation_command_owner)
set_target_properties(pal4_combat_property_terminal PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_executable(pal4_combat_property_terminal_tests EXCLUDE_FROM_ALL ../tests/combat/combat_property_terminal_tests.cpp)
target_link_libraries(pal4_combat_property_terminal_tests PRIVATE pal4_combat_property_terminal)
if(BUILD_TESTING)
    add_test(NAME pal4_combat_property_terminal_contract COMMAND pal4_combat_property_terminal_tests)
endif()
add_library(pal4_combat_stunt_actions STATIC combat/combat_stunt_effect.cpp
    combat/combat_stunt_effect_events.cpp combat/combat_stunt_actor_events.cpp combat/combat_stunt_action_effects.cpp
    combat/combat_stunt_action_child.cpp combat/combat_quick_stunt_child.cpp combat/combat_stunt_actions.cpp combat/combat_stunt_record_image.cpp
    session/game_data_skill_registry.cpp combat/stunt_action_task.cpp combat/stunt_action_task_create.cpp
    combat/stunt_action_process.cpp combat/stunt_action_callbacks.cpp
    combat/combat_stunt_sequence_task.cpp
    combat/combat_stunt_end_start.cpp combat/combat_end_action_task.cpp
    characters/actor_manager_combat_animation_lookup.cpp
    combat/combat_child_text_assignment.cpp)
target_link_libraries(pal4_combat_stunt_actions PUBLIC pal4_combat_skill_execution
    pal4_combat_actor_attack_events pal4_chapter_combat_stats_actors pal4_combat_actor_effect_owner
    pal4_combat_attack_actions pal4_combat_reaction_owner pal4_combat_animation_command_owner)
set_target_properties(pal4_combat_stunt_actions PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_combat_property_actions STATIC combat/combat_property_actions.cpp
    combat/combat_property_throw_projectile.cpp
    combat/combat_property_action_creation.cpp combat/combat_use_property_sequence_task.cpp
    combat/combat_use_property_sequence_start.cpp combat/combat_quick_use_property_sequence.cpp)
target_link_libraries(pal4_combat_property_actions PUBLIC pal4_combat_property_terminal
    pal4_combat_stunt_actions pal4_portable_arena)
set_target_properties(pal4_combat_property_actions PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_executable(pal4_combat_quick_stunt_child_tests EXCLUDE_FROM_ALL ../tests/combat/combat_quick_stunt_child_tests.cpp)
target_link_libraries(pal4_combat_quick_stunt_child_tests PRIVATE pal4_combat_stunt_actions)
add_library(pal4_combat_magic_actions STATIC
    combat/combat_magic_actions.cpp combat/combat_magic_action_child.cpp
    combat/combat_magic_action_effects.cpp combat/combat_magic_effect_events.cpp
    combat/combat_magic_actor_events.cpp combat/combat_magic_record_image.cpp
    combat/combat_cast_magic_effect.cpp
    session/game_data_magic_registry.cpp combat/cast_magic_sequence_task.cpp
    combat/quick_cast_magic_sequence_task.cpp combat/quick_cast_magic_sequence_completion.cpp
    combat/cast_magic_task.cpp
    combat/cast_magic_task_create.cpp combat/magic_action_task.cpp
    combat/magic_action_task_create.cpp characters/actor_manager_player_forwarders.cpp)
target_link_libraries(pal4_combat_magic_actions PUBLIC pal4_combat_stunt_actions)
set_target_properties(pal4_combat_magic_actions PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_executable(pal4_combat_cast_magic_effect_contract EXCLUDE_FROM_ALL ../tests/combat/combat_cast_magic_effect_tests.cpp)
target_link_libraries(pal4_combat_cast_magic_effect_contract PRIVATE pal4_combat_magic_actions)
add_library(pal4_chapter_combat_quick_end STATIC combat/quick_end.cpp
    combat/player_fled.cpp combat/combat_state_reset.cpp)
target_link_libraries(pal4_chapter_combat_quick_end PUBLIC pal4_chapter_combat_battle_session)
set_target_properties(pal4_chapter_combat_quick_end PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_combat_action_end STATIC combat/combat_action_end_owner.cpp combat/combat_actor_state_queries.cpp
    combat/combat_event_processor.cpp)
target_link_libraries(pal4_combat_action_end PUBLIC pal4_combat_start_owner pal4_combat_actor_turn_services)
set_target_properties(pal4_combat_action_end PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_combat_win_actions STATIC combat/combat_win_actions.cpp
    combat/combat_ending_level_effect.cpp tasks/level_up_action_task.cpp)
target_link_libraries(pal4_combat_win_actions PUBLIC pal4_combat_miss_actions
    pal4_combat_actor_turn_services pal4_combat_actor_effect_owner)
set_target_properties(pal4_combat_win_actions PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_effect_system_registry STATIC effects/effect_system_registry.cpp effects/effect_system_process.cpp)
target_link_libraries(pal4_effect_system_registry PUBLIC pal4_portable_scene_data pal4_portable_world)
target_link_libraries(pal4_portable_chapter_host PRIVATE pal4_effect_system_registry pal4_dialog_settings_portable)
set_target_properties(pal4_effect_system_registry PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_executable(pal4_effect_system_registry_contract EXCLUDE_FROM_ALL ../tests/graphics/effect_system_registry_tests.cpp)
target_link_libraries(pal4_effect_system_registry_contract PRIVATE pal4_effect_system_registry pal4_gameplay_crt_random)
add_library(pal4_scene_player_skill_execution STATIC scene/scene_player_skill_execution.cpp
    scene/scene_stunt_recovery.cpp
    combat/magic_window_requirements.cpp
    combat/magic_window_cost_processor.cpp
    scene/scene_player_equipment_refresh.cpp
    scene/scene_player_skill_collection.cpp
    characters/player_manager_slot_script_data.cpp
    scripting/script_skill_collection_cleanup.cpp)
target_link_libraries(pal4_scene_player_skill_execution PUBLIC pal4_combat_skill_execution
    pal4_portable_placement pal4_portable_world PRIVATE pal4_portable_script)
set_target_properties(pal4_scene_player_skill_execution PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_executable(pal4_scene_player_skill_outcome_tests EXCLUDE_FROM_ALL ../tests/scene/scene_player_skill_outcome_tests.cpp)
target_link_libraries(pal4_scene_player_skill_outcome_tests PRIVATE
    pal4_scene_player_skill_execution pal4_portable_combat_records)
add_executable(pal4_scene_player_equipment_refresh_tests EXCLUDE_FROM_ALL ../tests/scene/scene_player_equipment_refresh_tests.cpp)
target_link_libraries(pal4_scene_player_equipment_refresh_tests PRIVATE
    pal4_scene_player_skill_execution pal4_portable_combat_records)
target_link_libraries(pal4_combat_player_writeback PUBLIC pal4_scene_player_skill_execution)
add_library(pal4_chapter_combat_report STATIC combat/report.cpp
    combat/combat_report_preparer.cpp combat/combat_result_data_lifecycle.cpp)
target_link_libraries(pal4_chapter_combat_report PUBLIC pal4_chapter_combat_game_stats
    pal4_combat_start_owner pal4_portable_original_database)
set_target_properties(pal4_chapter_combat_report PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_chapter_combat_rewards STATIC combat/rewards.cpp
    combat/growth.cpp combat/combat_reward_processor.cpp
    session/game_data_role_database.cpp characters/actor_manager_player_state_records.cpp
    combat/combat_event_state_updater.cpp combat/combat_event_data_processor.cpp
    session/game_data_collection.cpp)
target_link_libraries(pal4_chapter_combat_rewards PUBLIC pal4_chapter_combat_report
    pal4_combat_skill_execution pal4_portable_inventory_save)
set_target_properties(pal4_chapter_combat_rewards PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_chapter_combat_battle_end STATIC combat/battle_end.cpp
    combat/combat_battle_end_dispatcher.cpp)
target_link_libraries(pal4_chapter_combat_battle_end PUBLIC pal4_chapter_combat_rewards
    pal4_chapter_combat_timed_events)
set_target_properties(pal4_chapter_combat_battle_end PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(pal4_combat_actor_manager_identity STATIC combat/combat_actor_manager_identity.cpp
    objects/game_object_frame_lifecycle.cpp)
target_link_libraries(pal4_combat_actor_manager_identity PUBLIC pal4_chapter_combat_system_owner pal4_portable_scene_data)
set_target_properties(pal4_combat_actor_manager_identity PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pal4_combat_start_owner PUBLIC pal4_combat_actor_manager_identity)
add_library(pal4_combat_actor_manager STATIC
    combat/combat_manager_preview_events.cpp combat/combat_manager_preview_identity.cpp
    combat/combat_manager_control_events.cpp combat/combat_manager_over_events.cpp
    characters/actor_manager_combat_preview.cpp characters/actor_manager_combat_visuals.cpp)
target_link_libraries(pal4_combat_actor_manager PUBLIC pal4_chapter_combat_stats_actors
    pal4_combat_actor_effect_owner pal4_combat_attack_actions pal4_combat_actor_manager_identity)
set_target_properties(pal4_combat_actor_manager PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_chapter_combat_system_end STATIC session/combat_system_end.cpp
    combat/end_borrowers.cpp combat/combat_system_end_combat.cpp)
target_link_libraries(pal4_chapter_combat_system_end PUBLIC pal4_chapter_combat_host_services
    pal4_chapter_combat_roster_retirement_original pal4_combat_dead_task_domain pal4_combat_actor_manager)
set_target_properties(pal4_chapter_combat_system_end PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_chapter_combat_battle_session STATIC combat/battle_session.cpp
    combat/combat_stage_attack_selection.cpp)
target_link_libraries(pal4_chapter_combat_battle_session PUBLIC pal4_chapter_combat_system_end
    pal4_combat_actor_frame pal4_combat_physical_services pal4_combat_normal_attack_effects pal4_combat_fend_off_services)
set_target_properties(pal4_chapter_combat_battle_session PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(pal4_chapter_combat_battle_flow STATIC combat/battle_flow.cpp)
add_library(pal4_combat_skill_damage_provider STATIC combat/combat_skill_damage_provider.cpp)
target_link_libraries(pal4_combat_skill_damage_provider PUBLIC pal4_combat_skill_execution pal4_portable_combat)
set_target_properties(pal4_combat_skill_damage_provider PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_sources(pal4_chapter_combat_battle_flow PRIVATE combat/scheduling.cpp)
target_sources(pal4_chapter_combat_battle_flow PRIVATE session/game_data_magic_behavior.cpp)
target_link_libraries(pal4_chapter_combat_battle_flow PUBLIC pal4_chapter_combat_battle_session
    pal4_combat_stunt_actions pal4_combat_magic_actions pal4_combat_property_actions pal4_combat_monster_ai pal4_combat_action_end
    pal4_combat_skill_damage_provider pal4_chapter_combat_roster_retirement_original)
set_target_properties(pal4_chapter_combat_battle_flow PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(TARGET pal4_librw_device)
    target_sources(pal4_librw_device PRIVATE ../render/librw/camera_screen_projection.cpp)
    add_library(pal4_camera_projection_game STATIC scene/camera_projection.cpp)
    target_include_directories(pal4_camera_projection_game PUBLIC ..)
    target_compile_features(pal4_camera_projection_game PUBLIC cxx_std_20)
    set_target_properties(pal4_camera_projection_game PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_link_libraries(pal4_librw_device PUBLIC pal4_camera_projection_game)
    add_library(pal4_librw_combat_screen_catalog STATIC ../render/librw/combat_screen_catalog.cpp
        session/game_manager_initializer.cpp effects/screen_effect_camera.cpp)
    target_link_libraries(pal4_librw_combat_screen_catalog PUBLIC pal4_combat_actor_manager pal4_librw_device pal4_screen_effect_game)
    set_target_properties(pal4_librw_combat_screen_catalog PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(pal4_librw_combat_system_end STATIC ../app/combat/system_end_original.cpp)
    target_link_libraries(pal4_librw_combat_system_end PUBLIC pal4_chapter_combat_system_end pal4_librw_combat_screen_catalog)
    set_target_properties(pal4_librw_combat_system_end PROPERTIES POSITION_INDEPENDENT_CODE ON)
endif()
target_link_libraries(pal4_combat_actor_start_contract PRIVATE
    pal4_combat_normal_attack_probability pal4_combat_normal_attack_processor
    pal4_combat_normal_attack_effects)
if(TARGET pal4_portable_combat_actor_start_tests)
    target_sources(pal4_portable_combat_actor_start_tests PRIVATE ../tests/combat/combat_normal_attack_probability_tests.cpp
        ../tests/combat/combat_death_event_fixture.cpp ../tests/combat/combat_joint_event_fixture.cpp
        ../tests/combat/combat_normal_attack_effects_tests.cpp ../tests/combat/combat_primary_state_transition_tests.cpp)
    target_link_libraries(pal4_portable_combat_actor_start_tests PRIVATE
        pal4_combat_attack_actions pal4_combat_normal_attack_probability pal4_combat_normal_attack_processor
        pal4_combat_normal_attack_effects)
endif()
target_sources(pal4_portable_chapter_host PRIVATE
    session/pet_owner.cpp effects/pet_manager.cpp effects/pet_manager_movement_updater.cpp)
target_sources(pal4_portable_chapter_host PRIVATE session/pal_object_owner.cpp
    objects/pal_object_manager.cpp objects/pal_object_manager_traversal.cpp
    events/callback_state_initializer.cpp)
add_executable(pal4_chapter_pal_object_owner_tests EXCLUDE_FROM_ALL ../tests/core/pal_object_owner_tests.cpp)
target_link_libraries(pal4_chapter_pal_object_owner_tests PRIVATE pal4_portable_chapter_host)
add_executable(pal4_chapter_pet_owner_tests EXCLUDE_FROM_ALL ../tests/core/pet_owner_tests.cpp)
target_link_libraries(pal4_chapter_pet_owner_tests PRIVATE pal4_portable_chapter_host)
if(BUILD_TESTING)
    set_target_properties(pal4_chapter_pet_owner_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME pal4_chapter_pet_owner_contract COMMAND pal4_chapter_pet_owner_tests)
endif()

# Combat world resources borrow the same arena source used by scene loading.
target_link_libraries(pal4_portable_combat PUBLIC pal4_portable_arena)

add_executable(pal4_portable_trade_tests EXCLUDE_FROM_ALL ../tests/inventory/portable_trade_tests.cpp)
target_link_libraries(pal4_portable_trade_tests PRIVATE pal4_portable_chapter_host)
add_executable(pal4_portable_enchantment_tests EXCLUDE_FROM_ALL ../tests/inventory/portable_enchantment_tests.cpp)
target_link_libraries(pal4_portable_enchantment_tests PRIVATE pal4_portable_chapter_host)
