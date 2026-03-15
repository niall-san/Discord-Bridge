# =============================================================================
# Plugin CMakeLists.txt — discord-bridge OBS plugin (shared library)
# =============================================================================
# Builds discord-bridge.dll which OBS loads as a frontend plugin.
# Links: libobs, obs-frontend-api, Qt6::Core, Qt6::Gui, Qt6::Widgets
# =============================================================================

set(PLUGIN_NAME discord-bridge)

# ---- Sources ----
set(PLUGIN_SOURCES
    plugin-main.cpp
    bridge-dock.cpp
    bridge-controller.cpp
    obs-video-capture.cpp
    obs-audio-mixer.cpp
    ipc-client.cpp
    settings.cpp
    log.cpp
)

set(PLUGIN_HEADERS
    bridge-dock.h
    bridge-controller.h
    obs-video-capture.h
    obs-audio-mixer.h
    ipc-client.h
    settings.h
    log.h
)

# ---- Build as shared library (MODULE = no import lib, loaded at runtime) ----
add_library(${PLUGIN_NAME} MODULE
    ${PLUGIN_SOURCES}
    ${PLUGIN_HEADERS}
)

# ---- Include paths ----
target_include_directories(${PLUGIN_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${SHARED_INCLUDE_DIR}
)

# ---- Link dependencies ----
target_link_libraries(${PLUGIN_NAME} PRIVATE
    libobs::libobs
    obs-frontend-api::obs-frontend-api
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
)

# ---- Qt MOC (Meta-Object Compiler) for our dock widget ----
set_target_properties(${PLUGIN_NAME} PROPERTIES
    AUTOMOC ON
    AUTOUIC ON
    AUTORCC ON
)

# ---- Windows-specific ----
target_compile_definitions(${PLUGIN_NAME} PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

# ---- Install ----
include(ObsPluginHelpers)
install_obs_plugin(${PLUGIN_NAME})
