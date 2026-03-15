#pragma once
// ============================================================================
// bridge_config.h — Shared constants for Discord Bridge OBS Plugin
// ============================================================================
// This header defines all names, sizes, and default values shared between the
// OBS plugin and the helper process. Both sides include this header to stay
// in sync on pipe names, shared memory names, and protocol defaults.
// ============================================================================

#include <cstdint>

namespace bridge {

// ---------------------------------------------------------------------------
// Protocol version — increment when shared structs change
// ---------------------------------------------------------------------------
constexpr uint32_t PROTOCOL_VERSION = 1;

// ---------------------------------------------------------------------------
// Named pipe for control messages (config, start/stop, heartbeat, status)
// ---------------------------------------------------------------------------
constexpr const wchar_t* PIPE_NAME = L"\\\\.\\pipe\\obs-discord-bridge-ctrl";
constexpr uint32_t PIPE_BUFFER_SIZE = 4096;   // bytes for pipe read/write buffers
constexpr uint32_t PIPE_TIMEOUT_MS  = 5000;   // connect timeout

// ---------------------------------------------------------------------------
// Named shared memory for video frames (double-buffered BGRA)
// ---------------------------------------------------------------------------
constexpr const wchar_t* VIDEO_SHMEM_NAME = L"Local\\obs-discord-bridge-video";
constexpr const wchar_t* VIDEO_EVENT_NAME = L"Local\\obs-discord-bridge-video-ready";

// ---------------------------------------------------------------------------
// Named shared memory for audio ring buffer (float32 stereo)
// ---------------------------------------------------------------------------
constexpr const wchar_t* AUDIO_SHMEM_NAME = L"Local\\obs-discord-bridge-audio";
constexpr const wchar_t* AUDIO_EVENT_NAME = L"Local\\obs-discord-bridge-audio-ready";

// ---------------------------------------------------------------------------
// Shutdown event — signaled to tell the helper to exit gracefully
// ---------------------------------------------------------------------------
constexpr const wchar_t* SHUTDOWN_EVENT_NAME = L"Local\\obs-discord-bridge-shutdown";

// ---------------------------------------------------------------------------
// Video defaults and limits
// ---------------------------------------------------------------------------
constexpr uint32_t DEFAULT_WIDTH      = 1920;
constexpr uint32_t DEFAULT_HEIGHT     = 1080;
constexpr uint32_t DEFAULT_FPS        = 30;
constexpr uint32_t MAX_WIDTH          = 2560;  // 1440p max for Discord Nitro
constexpr uint32_t MAX_HEIGHT         = 1440;
constexpr uint32_t BYTES_PER_PIXEL    = 4;     // BGRA

// Video shared memory sizing: header + 2 frame buffers at max resolution
// Max frame size = 2560 * 1440 * 4 = ~14.7 MB, two buffers = ~29.5 MB + header
constexpr uint32_t VIDEO_HEADER_SIZE  = 256;   // padded header
constexpr uint64_t MAX_FRAME_SIZE     = static_cast<uint64_t>(MAX_WIDTH) * MAX_HEIGHT * BYTES_PER_PIXEL;
constexpr uint64_t VIDEO_SHMEM_SIZE   = VIDEO_HEADER_SIZE + (MAX_FRAME_SIZE * 2);

// ---------------------------------------------------------------------------
// Audio defaults and limits
// ---------------------------------------------------------------------------
constexpr uint32_t AUDIO_SAMPLE_RATE  = 48000;
constexpr uint32_t AUDIO_CHANNELS     = 2;     // stereo
constexpr uint32_t AUDIO_BYTES_PER_SAMPLE = 4; // float32

// Audio ring buffer: 1 second of audio = 48000 * 2 * 4 = 384,000 bytes
// Round up to a nice power-of-two-friendly size
constexpr uint32_t AUDIO_RING_BUFFER_FRAMES = 48000;  // 1 second
constexpr uint32_t AUDIO_RING_BUFFER_SIZE   = AUDIO_RING_BUFFER_FRAMES * AUDIO_CHANNELS * AUDIO_BYTES_PER_SAMPLE;
constexpr uint32_t AUDIO_HEADER_SIZE  = 256;   // padded header
constexpr uint64_t AUDIO_SHMEM_SIZE   = AUDIO_HEADER_SIZE + AUDIO_RING_BUFFER_SIZE;

// ---------------------------------------------------------------------------
// Heartbeat
// ---------------------------------------------------------------------------
constexpr uint32_t HEARTBEAT_INTERVAL_MS = 1000;  // send heartbeat every 1 second
constexpr uint32_t HEARTBEAT_TIMEOUT_MS  = 5000;  // consider dead after 5 seconds

// ---------------------------------------------------------------------------
// Helper process
// ---------------------------------------------------------------------------
constexpr const wchar_t* HELPER_EXE_NAME     = L"obs-discord-share.exe";
constexpr const char*    HELPER_EXE_NAME_A   = "obs-discord-share.exe";
constexpr const wchar_t* HELPER_WINDOW_TITLE = L"OBS Discord Share";
constexpr const char*    HELPER_WINDOW_CLASS  = "OBSDiscordShareClass";

// ---------------------------------------------------------------------------
// Settings keys (used by plugin for obs_data_t persistence)
// ---------------------------------------------------------------------------
constexpr const char* SETTING_VIDEO_MODE       = "video_mode";
constexpr const char* SETTING_SCENE_NAME       = "scene_name";
constexpr const char* SETTING_SOURCE_NAME      = "source_name";
constexpr const char* SETTING_RESOLUTION       = "resolution_preset";
constexpr const char* SETTING_AUDIO_SOURCES    = "audio_sources";
constexpr const char* SETTING_AUTO_START       = "auto_start";
constexpr const char* SETTING_AUDIO_DEVICE     = "audio_device_name";

// ---------------------------------------------------------------------------
// Log prefix
// ---------------------------------------------------------------------------
constexpr const char* LOG_PREFIX_PLUGIN = "[DiscordBridge] ";
constexpr const char* LOG_PREFIX_HELPER = "[DiscordShare] ";

} // namespace bridge
