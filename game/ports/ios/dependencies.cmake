# The shader compiler runs on the build Mac. Only link device libraries.
include(FetchContent)
include(ExternalProject)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
# Static configure probes cannot validate -latomic. Apple Clang provides
# atomics directly. Avoid importing the build Mac's D-Bus headers via RTKit.
set(HAVE_LIBATOMIC OFF CACHE INTERNAL "No separate libatomic on iOS")
set(ALSOFT_RTKIT OFF CACHE BOOL "" FORCE)
set(ALSOFT_REQUIRE_COREAUDIO ON CACHE BOOL "" FORCE)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_VULKAN ON CACHE BOOL "" FORCE)
set(SDL_METAL ON CACHE BOOL "" FORCE)
set(SDL_OPENGL OFF CACHE BOOL "" FORCE)
set(SDL_OPENGLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(pal4_ios_sdl
    URL https://www.libsdl.org/release/SDL2-2.32.10.tar.gz
    URL_HASH SHA256=5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165)
FetchContent_MakeAvailable(pal4_ios_sdl)

set(SDL2MIXER_SAMPLES OFF CACHE BOOL "" FORCE)
set(SDL2MIXER_VENDORED OFF CACHE BOOL "" FORCE)
set(SDL2MIXER_MP3 ON CACHE BOOL "" FORCE)
set(SDL2MIXER_MP3_MINIMP3 ON CACHE BOOL "" FORCE)
foreach(codec FLAC MOD MIDI OPUS VORBIS WAVPACK MP3_MPG123)
    set(SDL2MIXER_${codec} OFF CACHE BOOL "" FORCE)
endforeach()
FetchContent_Declare(pal4_ios_mixer
    URL https://www.libsdl.org/projects/SDL_mixer/release/SDL2_mixer-2.8.1.tar.gz
    URL_HASH SHA256=cb760211b056bfe44f4a1e180cc7cb201137e4d1572f2002cc1be728efd22660)
FetchContent_MakeAvailable(pal4_ios_mixer)

FetchContent_Declare(pal4_ios_mvk
    URL https://github.com/KhronosGroup/MoltenVK/releases/download/v1.4.2/MoltenVK-ios.tar
    URL_HASH SHA256=b5d947b1660e6e9fed40b9cd2387e160aaab9e80b775c0cef7e14059405178c1)
FetchContent_MakeAvailable(pal4_ios_mvk)
set(mvk "${pal4_ios_mvk_SOURCE_DIR}/MoltenVK")
add_library(Vulkan::Vulkan STATIC IMPORTED GLOBAL)
set_target_properties(Vulkan::Vulkan PROPERTIES
    IMPORTED_LOCATION "${mvk}/static/MoltenVK.xcframework/ios-arm64/libMoltenVK.a"
    INTERFACE_INCLUDE_DIRECTORIES "${mvk}/include")
foreach(fw Metal Foundation QuartzCore CoreGraphics IOSurface UIKit)
    target_link_libraries(Vulkan::Vulkan INTERFACE "-framework ${fw}")
endforeach()

# Keep Bink decoding local to the app. No programs, network or host codecs.
set(ffprefix "${CMAKE_CURRENT_BINARY_DIR}/ffmpeg-ios")
set(fflibs "")
foreach(lib avformat avcodec swscale swresample avutil)
    list(APPEND fflibs "${ffprefix}/lib/lib${lib}.a")
endforeach()
file(MAKE_DIRECTORY "${ffprefix}/include")
execute_process(COMMAND xcrun --sdk iphoneos --show-sdk-path
    OUTPUT_VARIABLE ios_sdk OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
ExternalProject_Add(pal4_ios_ffmpeg_build
    URL https://ffmpeg.org/releases/ffmpeg-7.1.2.tar.xz
    URL_HASH SHA256=089bc60fb59d6aecc5d994ff530fd0dcb3ee39aa55867849a2bbc4e555f9c304
    CONFIGURE_COMMAND <SOURCE_DIR>/configure --prefix=${ffprefix}
        --target-os=darwin --arch=aarch64 --enable-cross-compile
        --cc=${CMAKE_C_COMPILER} --sysroot=${ios_sdk}
        "--extra-cflags=-arch arm64 -miphoneos-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET}"
        "--extra-ldflags=-arch arm64 -miphoneos-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET}"
        --disable-autodetect --disable-programs --disable-doc --disable-network
        --disable-everything --disable-shared --enable-static --enable-pic
        --disable-avdevice --disable-avfilter --enable-swscale --enable-swresample
        --enable-demuxer=bink --enable-decoder=bink,binkaudio_dct,binkaudio_rdft
    BUILD_COMMAND /usr/bin/make -j1
    INSTALL_COMMAND /usr/bin/make install
    INSTALL_BYPRODUCTS ${fflibs})
add_library(pal4_ios_ffmpeg INTERFACE)
target_include_directories(pal4_ios_ffmpeg INTERFACE "${ffprefix}/include")
target_link_libraries(pal4_ios_ffmpeg INTERFACE ${fflibs} z
    "-framework CoreFoundation" "-framework CoreVideo" "-framework CoreMedia")
