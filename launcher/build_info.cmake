# Port package numbers and the shared runtime version advance independently.
# Only depend on the two files used by this build, even with a warm CMake cache.
function(pal4_read_port_version port output)
    set(path "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/versions/${port}.txt")
    if(NOT CMAKE_SCRIPT_MODE_FILE)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    endif()
    file(READ "${path}" value)
    string(STRIP "${value}" value)
    if(NOT (port STREQUAL "linux" AND value STREQUAL "dev"))
        if(NOT value MATCHES "^(0|[1-9][0-9]*)[.](0|[1-9][0-9]*)[.](0|[1-9][0-9]*)$"
           OR value MATCHES "[0-9][0-9][0-9][0-9][0-9][0-9][0-9]")
            message(FATAL_ERROR "Invalid release version in ${path}")
        endif()
    endif()
    set(${output} "${value}" PARENT_SCOPE)
endfunction()
pal4_read_port_version(core PAL4_CORE_VERSION)

# About-page metadata. A source archive may have neither Git nor a checkout.
string(TIMESTAMP PAL4_BUILD_DAY "%Y-%m-%d" UTC)
set(PAL4_BUILD_REV "unknown")
if(DEFINED ENV{GITHUB_SHA} AND "$ENV{GITHUB_SHA}" MATCHES "^[0-9a-fA-F]+$")
    string(SUBSTRING "$ENV{GITHUB_SHA}" 0 10 PAL4_BUILD_REV)
elseif(EXISTS "${CMAKE_CURRENT_LIST_DIR}/../.git")
    find_package(Git QUIET)
    if(GIT_FOUND)
        execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --short=10 HEAD
            WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/.."
            OUTPUT_VARIABLE launcher_revision OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET RESULT_VARIABLE launcher_git_status TIMEOUT 5)
        if(launcher_git_status EQUAL 0 AND launcher_revision MATCHES "^[0-9a-fA-F]+$")
            set(PAL4_BUILD_REV "${launcher_revision}")
        endif()
    endif()
endif()

function(pal4_launcher_build_info target)
    target_compile_definitions(${target} PRIVATE
        PAL4_CORE_VERSION="${PAL4_CORE_VERSION}"
        PAL4_BUILD_DAY="${PAL4_BUILD_DAY}" PAL4_BUILD_REV="${PAL4_BUILD_REV}")
endfunction()
