#pragma once
// ============================================================================
// bridge_protocol.h — IPC message protocol for Discord Bridge
// ============================================================================
// Defines the control message types exchanged over the named pipe between
// the OBS plugin (client) and the helper process (server).
//
// Control channel: named pipe — small structured messages
// Data channels: shared memory — bulk video frames + audio samples
// ============================================================================

#include "bridge_config.h"
#include <cstdint>
#include <cstring>

namespace bridge {

// ---------------------------------------------------------------------------
// Message types sent over the control pipe
// ---------------------------------------------------------------------------
enum class MessageType : uint32_t {
    // Plugin → Helper
    HELLO           = 1,   // Initial handshake with protocol version
    CONFIGURE       = 2,   // Send capture configuration (resolution, FPS, etc.)
    START_CAPTURE   = 3,   // Begin reading frames/audio from shared memory
    STOP_CAPTURE    = 4,   // Stop reading (but keep connection)
    HEARTBEAT_PING  = 5,   // Keep-alive ping
    SHUTDOWN        = 6,   // Request helper to exit

    // Helper → Plugin
    HELLO_ACK       = 100, // Handshake accepted
    CONFIGURE_ACK   = 101, // Configuration applied
    STATUS_UPDATE   = 102, // Periodic status report
    HEARTBEAT_PONG  = 103, // Keep-alive response
    ERROR_MSG       = 104, // Error report
};

// ---------------------------------------------------------------------------
// Video source mode — what the plugin captures from OBS
// ---------------------------------------------------------------------------
enum class VideoMode : uint32_t {
    PROGRAM_OUTPUT = 0,   // Main program output (what goes to stream/recording)
    PREVIEW_OUTPUT = 1,   // Studio mode preview output
    SPECIFIC_SCENE = 2,   // A named scene
    SPECIFIC_SOURCE = 3,  // A named source
};

// ---------------------------------------------------------------------------
// Resolution presets
// ---------------------------------------------------------------------------
enum class ResolutionPreset : uint32_t {
    AUTO          = 0,   // Match OBS output or sensible default (1080p30)
    RES_720_30    = 1,   // 1280x720 @ 30 FPS
    RES_1080_30   = 2,   // 1920x1080 @ 30 FPS
    RES_1080_60   = 3,   // 1920x1080 @ 60 FPS
    RES_1440_30   = 4,   // 2560x1440 @ 30 FPS  (Discord Nitro)
    RES_1440_60   = 5,   // 2560x1440 @ 60 FPS  (Discord Nitro)
};

// Resolve a preset to actual width/height/fps
inline void resolvePreset(ResolutionPreset preset, uint32_t& w, uint32_t& h, uint32_t& fps) {
    switch (preset) {
    case ResolutionPreset::RES_720_30:  w = 1280; h = 720;  fps = 30; break;
    case ResolutionPreset::RES_1080_30: w = 1920; h = 1080; fps = 30; break;
    case ResolutionPreset::RES_1080_60: w = 1920; h = 1080; fps = 60; break;
    case ResolutionPreset::RES_1440_30: w = 2560; h = 1440; fps = 30; break;
    case ResolutionPreset::RES_1440_60: w = 2560; h = 1440; fps = 60; break;
    case ResolutionPreset::AUTO:
    default:
        w = DEFAULT_WIDTH; h = DEFAULT_HEIGHT; fps = DEFAULT_FPS; break;
    }
}

// ---------------------------------------------------------------------------
// Control message header — every message starts with this
// ---------------------------------------------------------------------------
struct MessageHeader {
    uint32_t    version;    // Must == PROTOCOL_VERSION
    MessageType type;
    uint32_t    payload_size;  // Size of payload following this header (bytes)
    uint32_t    reserved;

    MessageHeader() : version(PROTOCOL_VERSION), type(MessageType::HELLO),
                      payload_size(0), reserved(0) {}
    MessageHeader(MessageType t, uint32_t size = 0)
        : version(PROTOCOL_VERSION), type(t), payload_size(size), reserved(0) {}
};
static_assert(sizeof(MessageHeader) == 16, "MessageHeader must be 16 bytes");

// ---------------------------------------------------------------------------
// HELLO payload — plugin sends this first
// ---------------------------------------------------------------------------
struct HelloPayload {
    uint32_t protocol_version;
    uint32_t plugin_pid;       // Process ID of OBS (for diagnostics)
    uint32_t reserved[2];

    HelloPayload() : protocol_version(PROTOCOL_VERSION), plugin_pid(0) {
        reserved[0] = reserved[1] = 0;
    }
};
static_assert(sizeof(HelloPayload) == 16, "HelloPayload must be 16 bytes");

// ---------------------------------------------------------------------------
// HELLO_ACK payload — helper responds with this
// ---------------------------------------------------------------------------
struct HelloAckPayload {
    uint32_t protocol_version;
    uint32_t helper_pid;
    uint32_t reserved[2];

    HelloAckPayload() : protocol_version(PROTOCOL_VERSION), helper_pid(0) {
        reserved[0] = reserved[1] = 0;
    }
};
static_assert(sizeof(HelloAckPayload) == 16, "HelloAckPayload must be 16 bytes");

// ---------------------------------------------------------------------------
// CONFIGURE payload — sets the capture parameters
// ---------------------------------------------------------------------------
struct ConfigurePayload {
    VideoMode         video_mode;
    ResolutionPreset  resolution_preset;
    uint32_t          width;           // Resolved width
    uint32_t          height;          // Resolved height
    uint32_t          fps;             // Resolved FPS
    uint32_t          audio_channels;  // Number of audio channels (2 = stereo)
    uint32_t          audio_sample_rate;
    char              scene_name[256]; // For SPECIFIC_SCENE mode
    char              source_name[256]; // For SPECIFIC_SOURCE mode
    char              audio_device_name[256]; // Audio output device friendly name (empty = default)
    uint32_t          reserved[4];

    ConfigurePayload() : video_mode(VideoMode::PROGRAM_OUTPUT),
        resolution_preset(ResolutionPreset::AUTO),
        width(DEFAULT_WIDTH), height(DEFAULT_HEIGHT), fps(DEFAULT_FPS),
        audio_channels(AUDIO_CHANNELS), audio_sample_rate(AUDIO_SAMPLE_RATE) {
        memset(scene_name, 0, sizeof(scene_name));
        memset(source_name, 0, sizeof(source_name));
        memset(audio_device_name, 0, sizeof(audio_device_name));
        memset(reserved, 0, sizeof(reserved));
    }
};

// ---------------------------------------------------------------------------
// STATUS_UPDATE payload — helper reports its state
// ---------------------------------------------------------------------------
struct StatusPayload {
    uint32_t is_capturing;      // 1 = actively rendering frames
    uint32_t frames_rendered;   // Total frames rendered since start
    uint32_t frames_dropped;    // Frames that arrived too late / were skipped
    uint32_t audio_underruns;   // Audio buffer underruns
    uint32_t current_width;
    uint32_t current_height;
    uint32_t current_fps;
    uint32_t reserved;

    StatusPayload() : is_capturing(0), frames_rendered(0), frames_dropped(0),
        audio_underruns(0), current_width(0), current_height(0),
        current_fps(0), reserved(0) {}
};
static_assert(sizeof(StatusPayload) == 32, "StatusPayload must be 32 bytes");

// ---------------------------------------------------------------------------
// ERROR_MSG payload
// ---------------------------------------------------------------------------
struct ErrorPayload {
    uint32_t error_code;
    char     message[252];

    ErrorPayload() : error_code(0) { memset(message, 0, sizeof(message)); }
};
static_assert(sizeof(ErrorPayload) == 256, "ErrorPayload must be 256 bytes");

// Error codes
enum class ErrorCode : uint32_t {
    NONE                    = 0,
    VERSION_MISMATCH        = 1,
    SHMEM_OPEN_FAILED       = 2,
    RENDERER_INIT_FAILED    = 3,
    AUDIO_INIT_FAILED       = 4,
    INVALID_CONFIG          = 5,
    INTERNAL_ERROR          = 100,
};

} // namespace bridge
