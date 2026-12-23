# All Vulkan platforms use the same player and menu sources.
# The callers supply platform libraries, packaging, and version.
function(pal4_add_sdl_vulkan_player target)
    set(src "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    target_sources(${target} PRIVATE
        "${src}/main.cpp"
        "${src}/launch_options.cpp"
        "${src}/../../core/saves/save_thumbnail_png.cpp"
        "${src}/../../tests/routes/test_post_combat_route.cpp"
        "${src}/../../tests/routes/test_story_inputs.cpp"
        "${src}/mainline_input_plan.cpp"
        "${src}/media.cpp"
        "${src}/../../media/audio/audio.cpp" "${src}/../../media/audio/music_stream.cpp"
        "${src}/vulkan_player_options.cpp"
        "${src}/../../ui/rmlui/rmlui_picture_gallery.cpp" "${src}/../../ui/rmlui/rmlui_movie_gallery.cpp"
        "${src}/../../ui/rmlui/rmlui_title_cast.cpp" "${src}/../../ui/rmlui/rmlui_title_quiz.cpp"
        "${src}/../../ui/game/pal_test_window.cpp"
        "${src}/../../ui/game/pal_test_window_actions.cpp"
        "${src}/../../ui/game/pal_test_window_question_flow.cpp"
        "${src}/../../ui/game/pal_test_window_question_display.cpp"
        "${src}/../../ui/game/pal_test_window_member_events.cpp"
        "${src}/../../ui/game/pal_test_window_answer_input.cpp"
        "${src}/../../ui/game/ui_object_text_display.cpp"
        "${src}/../../ui/game/ui_object_panel_input.cpp")
    if(PAL4_IOS OR PAL4_DESKTOP_MACOS)
        set(apple_dir "${src}/../../ports/apple")
        target_sources(${target} PRIVATE "${apple_dir}/apple_launcher.mm" "${apple_dir}/apple_reports.mm"
            "${apple_dir}/apple_update.mm" "${src}/../../core/launcher/update_manifest.cpp")
        if(PAL4_DESKTOP_MACOS)
            target_sources(${target} PRIVATE "${apple_dir}/apple_panel.cpp")
        endif()
        set_source_files_properties("${apple_dir}/apple_launcher.mm" "${apple_dir}/apple_reports.mm"
            "${apple_dir}/apple_update.mm" PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
        target_link_libraries(${target} PRIVATE "-framework GameController")
    endif()
    if(NOT PAL4_DESKTOP_LINUX)
        target_sources(${target} PRIVATE "${src}/game_feedback.cpp" "${src}/../../ui/rmlui/feedback_view.cpp")
    endif()
    if(ANDROID OR PAL4_IOS)
        target_sources(${target} PRIVATE "${src}/mobile_vulkan_title_settings.cpp" "${src}/touch_controls.cpp" "${src}/../../ui/rmlui/rmlui_touch_controls.cpp")
    endif()
    if(ANDROID OR PAL4_IOS OR PAL4_DESKTOP_MACOS)
        set(ffmpeg_player "${src}/../../media/video/ffmpeg")
        target_sources(${target} PRIVATE "${ffmpeg_player}/bink_decoder.cpp"
            "${ffmpeg_player}/movie_player.cpp" "${ffmpeg_player}/movie_player_adapter.cpp")
    else()
        target_sources(${target} PRIVATE "${src}/../../media/video/movie_stream.cpp" "${src}/../../media/video/mpv_movie_player.cpp")
    endif()
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_compile_definitions(${target} PRIVATE PAL4_SDL_VULKAN=1)
    if(NOT ANDROID AND NOT PAL4_IOS)
        target_compile_definitions(${target} PRIVATE SDL_MAIN_HANDLED)
    endif()
    target_include_directories(${target} PRIVATE
        "${src}" "${src}/../../tests/routes")
    target_link_libraries(${target} PRIVATE
        pal4_vulkan_player_platform pal4_sdl_global_state
        pal4_audio_stream_core pal4_portable_chapter_host pal4_introduction_model
        pal4_rmlui_text_window pal4_portable_ui_navigation
        pal4_ui_text_image_activities pal4_png SDL2::SDL2)
endfunction()
