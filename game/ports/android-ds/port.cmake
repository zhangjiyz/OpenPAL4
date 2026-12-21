# Set before creating player, UI and Vulkan libraries. Conditional declarations
# in shared headers must agree in every translation unit in this build tree.
add_compile_definitions(PAL4_ANDROID_DUAL_SCREEN=1)
set(PAL4_ANDROID_DS_SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/cpp/secondary_screen.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/cpp/field_input.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/cpp/battle_art.cpp")
