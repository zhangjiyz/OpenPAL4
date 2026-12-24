cmake_minimum_required(VERSION 3.22)
project(openpal4_launcher LANGUAGES CXX)
include(CTest)
include(contracts.cmake)
if(BUILD_TESTING)
    find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)
    add_test(NAME launcher_layers COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_launcher_layers.py")
    add_test(NAME launcher_generated_ui COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/ui/generate.py" --check)
    add_test(NAME launcher_android_manifest COMMAND "${Python3_EXECUTABLE}" -B -m unittest discover
        -s "${CMAKE_CURRENT_SOURCE_DIR}/ports/android/tests" -p test_update_manifest.py)
    if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.26 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/ports/apple/tests/test_versions.py")
        add_test(NAME launcher_apple_versions COMMAND "${Python3_EXECUTABLE}" -B
            -m unittest discover -s "${CMAKE_CURRENT_SOURCE_DIR}/ports/apple/tests" -p "test_*.py")
    endif()
    if(UNIX AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../tools/portable/android_crash_receiver.py")
        add_test(NAME launcher_crash_receiver COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_crash_receiver.py")
    endif()
endif()
