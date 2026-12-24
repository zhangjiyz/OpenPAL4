# Compile the native launcher separately from the player. Its only project
# include path is the repository root; no SDL, Vulkan or game libraries.
function(pal4_add_apple_launcher target)
    set(dir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    set(native "${dir}/apple_launcher.mm" "${dir}/apple_storage.mm"
        "${dir}/apple_crash_upload.mm" "${dir}/apple_update.mm")
    if(PAL4_IOS)
        list(APPEND native "${dir}/../ios/self_signed_update.mm")
    else()
        list(APPEND native "${dir}/../macos/files.mm")
    endif()
    add_library(pal4_apple_launcher OBJECT ${native}
        "${dir}/../../core/import/data_import.cpp"
        "${dir}/../../core/update/update_manifest.cpp")
    set_target_properties(pal4_apple_launcher PROPERTIES
        CXX_STANDARD 20 CXX_STANDARD_REQUIRED YES OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED YES)
    target_include_directories(pal4_apple_launcher PRIVATE "${dir}/../../..")
    target_compile_options(pal4_apple_launcher PRIVATE "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
    pal4_launcher_build_info(pal4_apple_launcher)
    target_link_libraries(${target} PRIVATE pal4_apple_launcher
        "-framework GameController" "-framework UniformTypeIdentifiers")
endfunction()
