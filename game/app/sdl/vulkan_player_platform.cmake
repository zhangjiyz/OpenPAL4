# Application and UI composition for the Vulkan player.
function(pal4_add_vulkan_player_platform)
    set(_game "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../..")
    add_library(pal4_vulkan_player_platform STATIC "${_game}/render/vulkan/sdl_player_platform.cpp" "${_game}/render/vulkan/graphics_context_vulkan.cpp" "${_game}/render/vulkan/draw.cpp" "${_game}/render/vulkan/vulkan_frame_capture.cpp" "${_game}/render/vulkan/vulkan_system_background.cpp" "${_game}/ui/rmlui/rmlui_player_views.cpp")
    target_sources(pal4_vulkan_player_platform PRIVATE "${_game}/render/vulkan/vulkan_equipment_preview.cpp")
    if(WIN32 OR PAL4_DESKTOP_LINUX OR PAL4_DESKTOP_MACOS)
        target_sources(pal4_vulkan_player_platform PRIVATE "${_game}/app/sdl/vulkan_player_display_settings.cpp")
    endif()
    if(WIN32 OR ANDROID OR PAL4_DESKTOP_LINUX OR PAL4_DESKTOP_MACOS OR PAL4_IOS)
        target_sources(pal4_vulkan_player_platform PRIVATE "${_game}/render/vulkan/vulkan_cg.cpp")
        target_link_libraries(pal4_vulkan_player_platform PRIVATE pal4_portable_scene_cg)
    endif()
    target_sources(pal4_vulkan_player_platform PRIVATE
        "${_game}/ui/game/repeat_game_window.cpp"
        "${_game}/ui/game/click_game_window_lifecycle.cpp"
        "${_game}/ui/rmlui/rmlui_store_presentation.cpp"
        "${_game}/ui/rmlui/item_details.cpp"
        "${_game}/core/session/game_data_equipment_attribute_description.cpp"
        "${_game}/ui/rmlui/rmlui_forge.cpp"
        "${_game}/ui/rmlui/rmlui_inn_selector.cpp"
        "${_game}/ui/rmlui/rmlui_save_point.cpp" "${_game}/ui/rmlui/rmlui_chapter_poetry.cpp")
    target_sources(pal4_vulkan_player_platform PRIVATE
        "${_game}/render/vulkan/rmlui_combat_actor_visuals.cpp"
        "${_game}/render/vulkan/rmlui_scene_damage_feedback.cpp"
        "${_game}/ui/rmlui/rmlui_scene_hud_movement.cpp"
        "${_game}/ui/rmlui/rmlui_scene_minimap.cpp"
        "${_game}/ui/rmlui/mobile_touch.cpp"
        "${_game}/ui/rmlui/rmlui_combat_pages.cpp"
        "${_game}/ui/rmlui/rmlui_combat_actor_overlay.cpp"
        "${_game}/ui/rmlui/rmlui_combat_choice.cpp"
        "${_game}/app/combat/actor_visual_events.cpp"
        "${_game}/ui/game/combat_console_image_events.cpp" "${_game}/ui/game/combat_console_number_events.cpp"
        "${_game}/ui/rmlui/rmlui_combat_session.cpp"
        "${_game}/ui/rmlui/rmlui_combat_activities.cpp"
        "${_game}/ui/rmlui/rmlui_combat_update_platform.cpp"
        "${_game}/app/combat/render_hooks.cpp"
        "${_game}/app/combat/factory_core.cpp"
        "${_game}/app/combat/debug_report.cpp"
        "${_game}/app/combat/frame_assembly.cpp"
        "${_game}/app/combat/application.cpp"
        "${_game}/app/combat/portable_combat_application.cpp"
        "${_game}/app/combat/effects.cpp"
        "${_game}/app/combat/game_object.cpp"
        "${_game}/app/combat/input.cpp"
        "${_game}/app/combat/platform.cpp"
        "${_game}/app/combat/scene_platform.cpp"
        "${_game}/app/combat/sound_events.cpp"
        "${_game}/app/combat/start_managers.cpp"
        "${_game}/app/combat/combat_render_callback_slot.cpp"
        "${_game}/app/sdl/ui_input_services.cpp"
        "${_game}/ui/rmlui/rmlui_combat_staged_services.cpp"
        "${_game}/render/vulkan/vulkan_combat_staged_factory.cpp"
        "${_game}/app/combat/live_battle.cpp"
        "${_game}/core/session/combat_player_ready.cpp"
        "${_game}/ui/rmlui/rmlui_combat_action_factory.cpp"
        "${_game}/ui/rmlui/rmlui_combat_sequence.cpp"
        "${_game}/ui/rmlui/rmlui_combat_main.cpp"
        "${_game}/ui/rmlui/rmlui_combat_ending_input.cpp"
        "${_game}/ui/rmlui/rmlui_combat_ending_window.cpp"
        "${_game}/ui/rmlui/rmlui_combat_ending_session.cpp"
        "${_game}/ui/rmlui/rmlui_combat_live_ending.cpp"
        "${_game}/ui/rmlui/rmlui_combat_console_visuals.cpp"
        "${_game}/ui/rmlui/rmlui_combat_hints.cpp"
        "${_game}/render/vulkan/rmlui_combat_factory.cpp"
        "${_game}/ui/rmlui/rmlui_combat_selectors.cpp"
        "${_game}/render/vulkan/vulkan_game_over.cpp"
        "${_game}/render/vulkan/vulkan_logo_presentation.cpp"
        "${_game}/render/vulkan/vulkan_logo_runtime.cpp"
        "${_game}/render/vulkan/vulkan_logo_services.cpp"
        "${_game}/ui/game/combat_console_ui_initializer.cpp"
        "${_game}/ui/game/combat_result_icon_creator.cpp"
        "${_game}/core/combat/combat_end_sound_playback.cpp"
        "${_game}/core/combat/combat_action_lifecycle.cpp"
        "${_game}/app/combat/ending_presentation.cpp"
        "${_game}/app/combat/ending_tasks.cpp"
        "${_game}/app/combat/ending_sequence.cpp"
        "${_game}/app/combat/ending_level_up.cpp"
        "${_game}/app/combat/ending_actor_services.cpp"
        "${_game}/ui/game/control_page_binding_native.cpp"
        "${_game}/core/combat/combat_ending_window_input.cpp"
        "${_game}/core/combat/combat_ending_window_visibility.cpp"
        "${_game}/core/combat/combat_ending_window_elements.cpp"
        "${_game}/core/combat/combat_ending_window_constructor.cpp"
        "${_game}/core/combat/combat_ending_window_prize_events.cpp"
        "${_game}/core/combat/combat_ending_score_updater.cpp"
        "${_game}/core/combat/combat_ending_prize_text_updater.cpp"
        "${_game}/core/combat/combat_ending_result_shower.cpp"
        "${_game}/core/combat/combat_ending_task_sequence.cpp"
        "${_game}/core/combat/combat_ending_window_level_up.cpp"
        "${_game}/core/combat/combat_console_element_factory.cpp"
        "${_game}/core/combat/combat_result_move.cpp"
        "${_game}/core/combat/combat_result_audio.cpp"
        "${_game}/core/combat/combat_result_experience_updater.cpp"
        "${_game}/core/combat/combat_result_sound_element.cpp"
        "${_game}/core/combat/combat_result_task_actions.cpp"
        "${_game}/app/combat/main_input.cpp"
        "${_game}/core/session/combat_joint_result.cpp"
        "${_game}/ui/rmlui/rmlui_combat_role_state.cpp"
        "${_game}/core/combat/combat_role_state_elements.cpp"
        "${_game}/core/combat/combat_role_state_window.cpp"
        "${_game}/core/combat/combat_role_state_registration.cpp"
        "${_game}/core/characters/actor_manager_player_status_texts.cpp"
        "${_game}/core/combat/combat_console_refresh.cpp"
        "${_game}/core/combat/combat_console_image.cpp"
        "${_game}/core/combat/combat_console_animation.cpp"
        "${_game}/ui/rmlui/rmlui_system.cpp"
        "${_game}/ui/rmlui/rmlui_scene_help.cpp"
        "${_game}/ui/rmlui/rmlui_scene_help_state.cpp"
        "${_game}/ui/game/help_window.cpp"
        "${_game}/ui/game/ui_frame_transition_state.cpp"
        "${_game}/ui/rmlui/rmlui_magic_page.cpp"
        "${_game}/ui/rmlui/rmlui_property_browser.cpp"
        "${_game}/ui/rmlui/rmlui_property_targets.cpp"
        "${_game}/ui/rmlui/rmlui_equipment_page.cpp"
        "${_game}/app/sdl/magic_ui_catalog.cpp"
        "${_game}/core/combat/magic_window_skill_catalog.cpp"
        "${_game}/app/sdl/role_ui.cpp"
        "${_game}/core/session/game_data_role_database.cpp"
        "${_game}/core/characters/property_window_list.cpp"
        "${_game}/ui/game/role_state_window_initializer.cpp"
        "${_game}/ui/game/role_state_window_player_info.cpp"
        "${_game}/ui/game/role_state_window_selection.cpp"
        "${_game}/ui/game/role_state_window_interaction.cpp"
        "${_game}/ui/game/role_state_window_level_text.cpp"
        "${_game}/ui/game/role_state_window_events.cpp"
        "${_game}/ui/game/role_state_window_members.cpp"
        "${_game}/ui/game/role_state_window_constructor.cpp"
        "${_game}/ui/game/role_state_window_button_up.cpp"
        "${_game}/ui/game/role_state_window_player_swap.cpp"
        "${_game}/core/scene/minimap_scene_ui_actions.cpp"
        "${_game}/core/scene/minimap_scene_ui_skill_action.cpp"
        "${_game}/core/scene/minimap_scene_ui_movement_display.cpp"
        "${_game}/ui/game/ui_icon_catalog.cpp")
    target_compile_definitions(pal4_vulkan_player_platform PRIVATE PAL4_ROLE_VIEW_ONLY)
    target_include_directories(pal4_vulkan_player_platform PRIVATE "${_game}/app/sdl" "${_game}/core/session")
    target_compile_features(pal4_vulkan_player_platform PUBLIC cxx_std_20)
    target_link_libraries(pal4_vulkan_player_platform PUBLIC pal4_vulkan_backend pal4_vulkan_rmlui pal4_vulkan_sdl pal4_vulkan_chapter)
    target_link_libraries(pal4_vulkan_player_platform PRIVATE pal4_rmlui_control_page pal4_rmlui_dialogue pal4_rmlui_slot_list pal4_rmlui_text_window)
    target_link_libraries(pal4_vulkan_player_platform PRIVATE
        pal4_rmlui_draw_overlay pal4_chapter_combat_stats_actors pal4_chapter_ui_frame_manager
        pal4_chapter_combat_timed_events
        pal4_combat_console_events pal4_chapter_combat_battle_end pal4_combat_win_actions)
    target_link_libraries(pal4_vulkan_player_platform PRIVATE pal4_portable_mission_page pal4_rmlui_property pal4_rmlui_popup_menu pal4_rmlui_role_selector
        pal4_rmlui_system_menu pal4_player_magic_learning pal4_ui_xml pal4_combat_command_selection pal4_portable_combat_models
        pal4_combat_action_controller pal4_combat_skill_execution pal4_combat_start_owner
        pal4_chapter_combat_timed_events pal4_event_subscription_set
        pal4_combat_actor_renderables pal4_ui_text_image_activities
        pal4_chapter_combat_battle_flow pal4_chapter_combat_roster_retirement
        pal4_openal_combat_listener pal4_chapter_combat_quick_end
        pal4_chapter_combat_death_exit_services pal4_chapter_combat_start_preparation
        pal4_chapter_combat_prepare_settings pal4_chapter_combat_render_platform
        pal4_chapter_combat_model_lifecycle pal4_effect_group_renderer
        pal4_combat_console_hint_events pal4_chapter_combat_audio
        pal4_combat_player_writeback pal4_scene_player_skill_execution
        pal4_vulkan_combat_screen pal4_sdl_game_over_runtime)
    if(MSVC)
        target_compile_options(pal4_vulkan_player_platform PRIVATE /utf-8)
    endif()
endfunction()
