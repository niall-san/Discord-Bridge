# =============================================================================
# Discord Bridge OBS Plugin — Root CMakeLists.txt
# =============================================================================
# Build an OBS plugin (discord-bridge.dll) and a helper executable
# (obs-discord-share.exe) for sending OBS output to a Discord-shareable window.
#
# Prerequisites:
#   - Visual Studio 2022/2025 with C++ desktop workload
#   - CMake 3.24+
#   - OBS Studio 32.x installed (DLLs used to generate import libraries)
#   - Internet connection on first configure (downloads OBS source for headers)
#   - Qt6 is fetched automatically via vcpkg manifest
#
# Configure (auto-detects OBS install and vcpkg):
#   cmake -B build -A x64
#
# Or with explicit paths:
#   cmake -B build -A x64 -DOBS_DIR="C:/Program Files/obs-studio"
#
# Build:
#   cmake --build build --config RelWithDebInfo
# =============================================================================

cmake_minimum_required(VERSION 3.24)

# ---- Auto-detect vcpkg toolchain (must be before project()) ----
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    # Check VCPKG_ROOT env var first, then common VS-bundled locations
    foreach(_vcpkg_candidate
        "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake"
        "C:/Program Files/Microsoft Visual Studio/18/Community/VC/vcpkg/scripts/buildsystems/vcpkg.cmake"
        "C:/Program Files/Microsoft Visual Studio/2022/Community/VC/vcpkg/scripts/buildsystems/vcpkg.cmake"
        "C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/vcpkg/scripts/buildsystems/vcpkg.cmake"
        "C:/vcpkg/scripts/buildsystems/vcpkg.cmake"
    )
        if(EXISTS "${_vcpkg_candidate}")
            set(CMAKE_TOOLCHAIN_FILE "${_vcpkg_candidate}" CACHE STRING "vcpkg toolchain" FORCE)
            message(STATUS "Auto-detected vcpkg: ${_vcpkg_candidate}")
            break()
        endif()
    endforeach()
endif()

if(NOT DEFINED VCPKG_TARGET_TRIPLET)
    set(VCPKG_TARGET_TRIPLET "x64-windows" CACHE STRING "vcpkg triplet")
endif()

# ---- Project ----
project(discord-bridge
    VERSION 0.2.0
    DESCRIPTION "OBS Plugin: Send OBS output to a Discord-shareable window"
    LANGUAGES CXX
)

# ---- Windows only ----
if(NOT WIN32)
    message(FATAL_ERROR "Discord Bridge is Windows-only.")
endif()

# ---- C++17 ----
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---- Add our cmake/ directory to module path ----
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# ---- Set up OBS SDK (download headers + generate import libs from DLLs) ----
include(SetupOBS)

# ---- Find Qt 6 (provided by vcpkg manifest) ----
find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)

# ---- Shared include directory (protocol headers) ----
set(SHARED_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shared")

# ---- Subdirectories ----
add_subdirectory(plugin)
add_subdirectory(helper)

# ---- Summary ----
message(STATUS "")
message(STATUS "=== Discord Bridge OBS Plugin ===")
message(STATUS "  Version:    ${PROJECT_VERSION}")
message(STATUS "  OBS:        ${OBS_VERSION} @ ${OBS_DIR}")
message(STATUS "  Qt6:        ${Qt6_DIR}")
message(STATUS "  Generator:  ${CMAKE_GENERATOR}")
message(STATUS "=================================")
message(STATUS "")
