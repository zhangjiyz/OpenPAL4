include("${CMAKE_CURRENT_LIST_DIR}/../../build_info.cmake")

# Each application owns its build number. The two macOS architectures are
# separate download channels of the same application, not separate versions.
function(pal4_read_apple_version port)
    if(NOT port MATCHES "^(ios|macos)$")
        message(FATAL_ERROR "Unknown Apple port: ${port}")
    endif()
    pal4_read_port_version("${port}" version)
    set(path "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../versions/${port}-code.txt")
    if(NOT CMAKE_SCRIPT_MODE_FILE)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    endif()
    file(READ "${path}" code)
    string(STRIP "${code}" code)
    if(NOT code MATCHES "^[1-9][0-9]*$" OR code GREATER 2100000000)
        message(FATAL_ERROR "Invalid Apple bundle build number in ${path}")
    endif()
    set(PAL4_APPLE_VERSION "${version}" PARENT_SCOPE)
    set(PAL4_APPLE_BUILD "${code}" PARENT_SCOPE)
endfunction()

# The official port workflows explicitly opt in. Source builds default to offline.
set(PAL4_APPLE_UPDATE_REPO "" CACHE STRING "Gitee owner/repo for Apple updates")
if(NOT PAL4_APPLE_UPDATE_REPO STREQUAL "")
    if(NOT PAL4_APPLE_UPDATE_REPO MATCHES "^[A-Za-z0-9_-][A-Za-z0-9_.-]*/[A-Za-z0-9_-][A-Za-z0-9_.-]*$")
        message(FATAL_ERROR "PAL4_APPLE_UPDATE_REPO must be a Gitee owner/repo slug")
    endif()
    set_source_files_properties("${CMAKE_CURRENT_LIST_DIR}/apple_update.mm" PROPERTIES
        COMPILE_DEFINITIONS "PAL4_APPLE_UPDATE_REPO=\"${PAL4_APPLE_UPDATE_REPO}\"")
endif()
