# =============================================================================
# Helper CMakeLists.txt — obs-discord-share helper executable
# =============================================================================
# Builds obs-discord-share.exe: a lightweight Win32 window that renders
# video frames and plays audio received from the OBS plugin over IPC.
# Links: d3d11, dxgi, ole32 (WASAPI), user32, kernel32
# =============================================================================

set(HELPER_NAME obs-discord-share)

# ---- Sources ----
set(HELPER_SOURCES
    main.cpp
    app.cpp
    window.cpp
    renderer.cpp
    audio-player.cpp
    ipc-server.cpp
    log.cpp
)

set(HELPER_HEADERS
    app.h
    window.h
    renderer.h
    audio-player.h
    ipc-server.h
    log.h
)

# ---- Build as Win32 GUI executable (no console window) ----
add_executable(${HELPER_NAME} WIN32
    ${HELPER_SOURCES}
    ${HELPER_HEADERS}
)

# ---- Include paths ----
target_include_directories(${HELPER_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${SHARED_INCLUDE_DIR}
)

# ---- Link Windows system libraries ----
target_link_libraries(${HELPER_NAME} PRIVATE
    d3d11          # DirectX 11 rendering
    dxgi           # DXGI swap chain
    d3dcompiler    # Shader compilation
    ole32          # COM init (CoInitializeEx for WASAPI)
    user32         # Win32 windowing
    kernel32       # Named pipes, shared memory, events
)

# ---- Compiler definitions ----
target_compile_definitions(${HELPER_NAME} PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

# ---- Install ----
include(ObsPluginHelpers)
install_obs_helper(${HELPER_NAME})
