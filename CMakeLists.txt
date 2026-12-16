cmake_minimum_required(VERSION 3.28)

# Must precede project(): vcpkg reads the manifest features when the toolchain loads.
option(DANJI_BUILD_PROTOTYPES "Build feasibility prototypes in tools/prototypes" ON)
if(DANJI_BUILD_PROTOTYPES)
    list(APPEND VCPKG_MANIFEST_FEATURES "prototypes")
endif()

project(DanjiCam
    VERSION 0.0.1
    DESCRIPTION "Native Windows virtual camera studio"
    LANGUAGES CXX)

if(NOT WIN32 OR NOT MSVC)
    message(FATAL_ERROR "Danji Cam builds only on Windows with MSVC (FR-01). Use a VS Developer shell and a CMake preset.")
endif()

option(DANJI_BUILD_APP   "Build the Qt studio application (requires Qt 6, see docs/development/BUILDING.md)" ON)
option(DANJI_BUILD_TESTS "Build the test suite" ON)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Dynamic CRT everywhere, matching the x64-windows-static-md vcpkg triplet and Qt.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(DanjiTargets)

find_package(spdlog CONFIG REQUIRED)

if(DANJI_BUILD_TESTS)
    enable_testing()
endif()

add_subdirectory(src)

if(DANJI_BUILD_APP)
    add_subdirectory(apps/danjicam)
endif()

add_subdirectory(tools/vcam)                 # virtual camera status/remove/probe (used by register.ps1)

if(DANJI_BUILD_TESTS)
    add_subdirectory(tests)
    add_subdirectory(tools/tracking_probe)   # developer tool: set-A parity against MediaPipe
    add_subdirectory(tools/clip_eval)        # developer tool: the engine on video clips (P6)
endif()

if(DANJI_BUILD_PROTOTYPES)
    add_subdirectory(tools/prototypes)
endif()
