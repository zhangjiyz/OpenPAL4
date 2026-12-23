# Keep both Apple bundles on the same release as android-v0.1.27-c28.
set(PAL4_APPLE_VERSION "0.1.27")
set(PAL4_APPLE_BUILD "28")

# Local and CI builds stay offline unless a publisher selects a repository.
set(PAL4_APPLE_UPDATE_REPO "" CACHE STRING "Gitee owner/repo for Apple updates")
if(NOT PAL4_APPLE_UPDATE_REPO STREQUAL "")
    if(NOT PAL4_APPLE_UPDATE_REPO MATCHES "^[A-Za-z0-9_-][A-Za-z0-9_.-]*/[A-Za-z0-9_-][A-Za-z0-9_.-]*$")
        message(FATAL_ERROR "PAL4_APPLE_UPDATE_REPO must be a Gitee owner/repo slug")
    endif()
    set_source_files_properties("${CMAKE_CURRENT_LIST_DIR}/apple_update.mm" PROPERTIES
        COMPILE_DEFINITIONS "PAL4_APPLE_UPDATE_REPO=\"${PAL4_APPLE_UPDATE_REPO}\"")
endif()
