cmake_minimum_required(VERSION 3.26)
project(pal4_android LANGUAGES C CXX)
include("${CMAKE_CURRENT_SOURCE_DIR}/vulkan_backend.cmake")

add_subdirectory("${PORTS_ROOT}/../../launcher/ports/android" "${CMAKE_CURRENT_BINARY_DIR}/launcher")
