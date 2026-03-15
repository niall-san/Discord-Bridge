// ============================================================================
// settings.cpp — Plugin settings persistence implementation
// ============================================================================

#include "settings.h"
#include "log.h"
#include <obs-module.h>
#include <obs-data.h>
#include <obs-frontend-api.h>
#include <filesystem>

namespace bridge {

// ---------------------------------------------------------------------------
// File path for settings JSON — stored alongside other OBS plugin configs
// ---------------------------------------------------------------------------
std::string getSettingsFilePath()
{
    // OBS stores configs in  %APPDATA%/obs-studio/plugin_config/
    // We use our own subfolder: plugin_config/discord-bridge/settings.json
    char* config_dir = obs_module_config_path("settings.json");
    std::string path;
    if (config_dir) {
        path = config_dir;
        bfree(config_dir);
    }
    return path;
}

// ---------------------------------------------------------------------------
// Load
// ---------------------------------------------------------------------------
BridgeSettings loadSettings()
{
    BridgeSettings settings;

    std::string path = getSettingsFilePath();
    if (path.empty()) {
        bridge_log(LOG_WARNING, "Could not determine settings path, using defaults");
        return settings;
    }

    // Load JSON file via OBS data API
    obs_data_t* data = obs_data_create_from_json_file(path.c_str());
    if (!data) {
        bridge_log(LOG_INFO, "No settings file found at %s, using defaults", path.c_str());
        return settings;
    }

    settings.video_mode = static_cast<VideoMode>(
        obs_data_get_int(data, SETTING_VIDEO_MODE));
    settings.resolution = static_cast<ResolutionPreset>(
        obs_data_get_int(data, SETTING_RESOLUTION));
    settings.scene_name = obs_data_get_string(data, SETTING_SCENE_NAME);
    settings.source_name = obs_data_get_string(data, SETTING_SOURCE_NAME);
    settings.auto_start = obs_data_get_bool(data, SETTING_AUTO_START);
    settings.audio_device_name = obs_data_get_string(data, SETTING_AUDIO_DEVICE);

    // Load audio source list
    obs_data_array_t* audio_arr = obs_data_get_array(data, SETTING_AUDIO_SOURCES);
    if (audio_arr) {
        size_t count = obs_data_array_count(audio_arr);
        for (size_t i = 0; i < count; i++) {
            obs_data_t* item = obs_data_array_item(audio_arr, i);
            const char* name = obs_data_get_string(item, "name");
            if (name && name[0])
                settings.audio_sources.push_back(name);
            obs_data_release(item);
        }
        obs_data_array_release(audio_arr);
    }

    obs_data_release(data);

    settings.resolveResolution();
    bridge_log(LOG_INFO, "Loaded settings: mode=%d, res=%d (%dx%d@%d)",
               (int)settings.video_mode, (int)settings.resolution,
               settings.width, settings.height, settings.fps);
    return settings;
}

// ---------------------------------------------------------------------------
// Save
// ---------------------------------------------------------------------------
void saveSettings(const BridgeSettings& settings)
{
    std::string path = getSettingsFilePath();
    if (path.empty()) {
        bridge_log(LOG_ERROR, "Could not determine settings path, cannot save");
        return;
    }

    // Ensure directory exists
    std::filesystem::path dir = std::filesystem::path(path).parent_path();
    if (!dir.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
    }

    obs_data_t* data = obs_data_create();

    obs_data_set_int(data, SETTING_VIDEO_MODE, static_cast<int>(settings.video_mode));
    obs_data_set_int(data, SETTING_RESOLUTION, static_cast<int>(settings.resolution));
    obs_data_set_string(data, SETTING_SCENE_NAME, settings.scene_name.c_str());
    obs_data_set_string(data, SETTING_SOURCE_NAME, settings.source_name.c_str());
    obs_data_set_bool(data, SETTING_AUTO_START, settings.auto_start);
    obs_data_set_string(data, SETTING_AUDIO_DEVICE, settings.audio_device_name.c_str());

    // Save audio source list
    obs_data_array_t* audio_arr = obs_data_array_create();
    for (const auto& name : settings.audio_sources) {
        obs_data_t* item = obs_data_create();
        obs_data_set_string(item, "name", name.c_str());
        obs_data_array_push_back(audio_arr, item);
        obs_data_release(item);
    }
    obs_data_set_array(data, SETTING_AUDIO_SOURCES, audio_arr);
    obs_data_array_release(audio_arr);

    if (!obs_data_save_json_safe(data, path.c_str(), ".tmp", ".bak")) {
        bridge_log(LOG_ERROR, "Failed to save settings to %s", path.c_str());
    } else {
        bridge_log(LOG_INFO, "Settings saved to %s", path.c_str());
    }

    obs_data_release(data);
}

} // namespace bridge
