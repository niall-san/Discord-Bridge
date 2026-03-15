#pragma once
// ============================================================================
// settings.h — Plugin settings persistence
// ============================================================================
// Saves and loads Discord Bridge configuration using OBS obs_data_t and JSON.
// Settings are stored in the OBS config directory so they survive restarts.
// ============================================================================

#include "bridge_protocol.h"
#include <string>
#include <vector>

namespace bridge {

// All user-configurable bridge settings in one struct
struct BridgeSettings {
    VideoMode         video_mode    = VideoMode::PROGRAM_OUTPUT;
    ResolutionPreset  resolution    = ResolutionPreset::AUTO;
    std::string       scene_name;
    std::string       source_name;
    std::vector<std::string> audio_sources;   // Names of selected audio sources
    std::string       audio_device_name;         // Audio output device (empty = default)
    bool              auto_start    = false;

    // Resolved values (computed from preset)
    uint32_t          width  = DEFAULT_WIDTH;
    uint32_t          height = DEFAULT_HEIGHT;
    uint32_t          fps    = DEFAULT_FPS;

    void resolveResolution() {
        resolvePreset(resolution, width, height, fps);
    }
};

// Load settings from OBS config directory. Returns defaults if file doesn't exist.
BridgeSettings loadSettings();

// Save settings to OBS config directory.
void saveSettings(const BridgeSettings& settings);

// Get the full path to our settings JSON file.
std::string getSettingsFilePath();

} // namespace bridge
