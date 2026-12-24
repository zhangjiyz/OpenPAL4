# Start and import without loading the SDL/Vulkan game or its media libraries.
add_library(pal4_launcher SHARED
    jni/launcher_flow_jni.cpp
    jni/launcher_data_jni.cpp
    jni/launcher_update_jni.cpp
    ../../core/import/data_import.cpp
    ../../core/update/update_manifest.cpp)
target_compile_features(pal4_launcher PRIVATE cxx_std_20)
target_include_directories(pal4_launcher PRIVATE ../../.. ../../../game)
target_link_options(pal4_launcher PRIVATE "-Wl,-z,max-page-size=16384" "-Wl,--exclude-libs,ALL")
