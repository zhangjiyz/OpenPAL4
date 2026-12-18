# Keep Homebrew build tools separate from the target libraries.
include(FetchContent)
include(ExternalProject)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(ALSOFT_RTKIT OFF CACHE BOOL "" FORCE)
set(ALSOFT_BACKEND_PORTAUDIO OFF CACHE BOOL "" FORCE)
set(ALSOFT_REQUIRE_COREAUDIO ON CACHE BOOL "" FORCE)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_VULKAN ON CACHE BOOL "" FORCE)
set(SDL_METAL ON CACHE BOOL "" FORCE)
set(SDL_OPENGL OFF CACHE BOOL "" FORCE)
set(SDL_OPENGLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(pal4_macos_sdl
    URL https://www.libsdl.org/release/SDL2-2.32.10.tar.gz
    URL_HASH SHA256=5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165)
FetchContent_MakeAvailable(pal4_macos_sdl)

set(SDL2MIXER_SAMPLES OFF CACHE BOOL "" FORCE)
set(SDL2MIXER_VENDORED OFF CACHE BOOL "" FORCE)
set(SDL2MIXER_MP3 ON CACHE BOOL "" FORCE)
set(SDL2MIXER_MP3_MINIMP3 ON CACHE BOOL "" FORCE)
foreach(codec FLAC MOD MIDI OPUS VORBIS WAVPACK MP3_MPG123)
    set(SDL2MIXER_${codec} OFF CACHE BOOL "" FORCE)
endforeach()
FetchContent_Declare(pal4_macos_mixer
    URL https://www.libsdl.org/projects/SDL_mixer/release/SDL2_mixer-2.8.1.tar.gz
    URL_HASH SHA256=cb760211b056bfe44f4a1e180cc7cb201137e4d1572f2002cc1be728efd22660)
FetchContent_MakeAvailable(pal4_macos_mixer)

FetchContent_Declare(pal4_macos_mvk
    URL https://github.com/KhronosGroup/MoltenVK/releases/download/v1.4.2/MoltenVK-macos.tar
    URL_HASH SHA256=f95765a6229cb7b915990a2890ce12ebe36a730b021545d3d52ae69ce4c4024e)
FetchContent_MakeAvailable(pal4_macos_mvk)
set(mvk "${pal4_macos_mvk_SOURCE_DIR}/MoltenVK")
add_library(Vulkan::Vulkan STATIC IMPORTED GLOBAL)
set_target_properties(Vulkan::Vulkan PROPERTIES
    IMPORTED_LOCATION "${mvk}/static/MoltenVK.xcframework/macos-arm64_x86_64/libMoltenVK.a"
    INTERFACE_INCLUDE_DIRECTORIES "${mvk}/include")
foreach(fw Metal Foundation QuartzCore CoreGraphics IOSurface AppKit IOKit)
    target_link_libraries(Vulkan::Vulkan INTERFACE "-framework ${fw}")
endforeach()

# Keep Bink decoding local to the app. No programs, network or host codecs.
set(ffprefix "${CMAKE_CURRENT_BINARY_DIR}/ffmpeg-macos")
set(fflibs "")
foreach(lib avformat avcodec swscale swresample avutil)
    list(APPEND fflibs "${ffprefix}/lib/lib${lib}.a")
endforeach()
file(MAKE_DIRECTORY "${ffprefix}/include")
execute_process(COMMAND xcrun --sdk macosx --show-sdk-path
    OUTPUT_VARIABLE mac_sdk OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
if(CMAKE_OSX_ARCHITECTURES STREQUAL "arm64")
    set(ffarch aarch64)
else()
    set(ffarch x86_64 --disable-x86asm)
endif()
ExternalProject_Add(pal4_macos_ffmpeg_build
    URL https://ffmpeg.org/releases/ffmpeg-7.1.2.tar.xz
    URL_HASH SHA256=089bc60fb59d6aecc5d994ff530fd0dcb3ee39aa55867849a2bbc4e555f9c304
    CONFIGURE_COMMAND <SOURCE_DIR>/configure --prefix=${ffprefix}
        --target-os=darwin --arch=${ffarch} --enable-cross-compile
        --cc=${CMAKE_C_COMPILER} --sysroot=${mac_sdk}
        "--extra-cflags=-arch ${CMAKE_OSX_ARCHITECTURES} -mmacosx-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET}"
        "--extra-ldflags=-arch ${CMAKE_OSX_ARCHITECTURES} -mmacosx-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET}"
        --disable-autodetect --disable-programs --disable-doc --disable-network
        --disable-everything --disable-shared --enable-static --enable-pic
        --disable-avdevice --disable-avfilter --enable-swscale --enable-swresample
        --enable-demuxer=bink --enable-decoder=bink,binkaudio_dct,binkaudio_rdft
    BUILD_COMMAND /usr/bin/make -j4
    INSTALL_COMMAND /usr/bin/make install
    INSTALL_BYPRODUCTS ${fflibs})
add_library(pal4_macos_ffmpeg INTERFACE)
target_include_directories(pal4_macos_ffmpeg INTERFACE "${ffprefix}/include")
target_link_libraries(pal4_macos_ffmpeg INTERFACE ${fflibs} z
    "-framework CoreFoundation" "-framework CoreVideo" "-framework CoreMedia")
