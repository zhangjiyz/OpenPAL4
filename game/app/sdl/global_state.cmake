# One settings/config owner for all SDL application entry points.
function(pal4_add_sdl_global_state sdl_target)
    if(TARGET pal4_sdl_global_state)
        return()
    endif()
    set(global_dir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    add_library(pal4_sdl_global_state STATIC
        "${global_dir}/sdl_global_state.cpp"
        "${global_dir}/game_config_runtime.cpp")
    target_include_directories(pal4_sdl_global_state PUBLIC "${global_dir}")
    target_link_libraries(pal4_sdl_global_state PUBLIC
        pal4_chapter_global_state pal4_portable_chapter_host "${sdl_target}")
    if(BUILD_TESTING AND NOT CMAKE_CROSSCOMPILING)
        set(PAL4_TEST_ORIGINAL_ROOT "" CACHE PATH "Optional original game root for read-only fixture tests")
        if(PAL4_TEST_ORIGINAL_ROOT)
            add_executable(pal4_sdl_global_state_original_tests
                "${global_dir}/../../tests/core/sdl_global_state_original_tests.cpp")
            target_link_libraries(pal4_sdl_global_state_original_tests PRIVATE pal4_sdl_global_state)
            add_test(NAME pal4_sdl_global_state_original_contract
                COMMAND pal4_sdl_global_state_original_tests "${PAL4_TEST_ORIGINAL_ROOT}")
            if(WIN32)
                set_tests_properties(pal4_sdl_global_state_original_contract PROPERTIES
                    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:${sdl_target}>")
            endif()
        endif()
    endif()
endfunction()
