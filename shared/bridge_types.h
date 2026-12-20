#pragma once
// ============================================================================
// bridge_types.h — Shared memory layout structures for Discord Bridge
// ============================================================================
// Defines the exact memory layout for the video and audio shared memory
// regions. Both plugin and helper map the same shared memory and interpret
// these structures identically.
//
// IMPORTANT: These structs are placed at the start of memory-mapped regions.
// Do not add virtual functions or non-trivial constructors. Keep POD-like.
// Alignment is enforced with padding fields.
// ============================================================================

#include "bridge_config.h"
#include <atomic>
#include <cstdint>

namespace bridge {

// ---------------------------------------------------------------------------
// Video shared memory header
// ---------------------------------------------------------------------------
// Video frames never leave the GPU. The plugin renders OBS's main texture
// into a small ring of D3D11 textures created with a keyed mutex and a legacy
// (global) DXGI shared handle. The helper opens the same textures on the same
// adapter and copies the latest one into its own texture.
//
// Synchronization: both sides use keyed-mutex key 0 purely for mutual
// exclusion (acquire 0 / release 0). The plugin never blocks: if a texture is
// busy it tries the next one or drops the frame.
//
// Publishing a frame (plugin):
//   1. render into textures[i] (holding its keyed mutex)
//   2. latest_index = i, then ++frame_counter
//   3. SetEvent(video_ready)
//
// If OBS rebuilds its D3D device the shared handles change; the plugin then
// rewrites texture_handles[] and bumps handles_generation.
// ---------------------------------------------------------------------------
constexpr uint32_t VIDEO_TEXTURE_COUNT = 3;

struct SharedVideoHeader {
    uint32_t version;             // Must == PROTOCOL_VERSION
    uint32_t width;               // Shared texture width in pixels
    uint32_t height;              // Shared texture height in pixels
    uint32_t fps;                 // Target frames per second
    uint32_t format;              // 0 = BGRA8 (sRGB-encoded values)
    uint32_t texture_count;       // == VIDEO_TEXTURE_COUNT

    // Adapter OBS renders on (the helper must open the textures on it)
    uint32_t adapter_luid_low;
    int32_t  adapter_luid_high;

    // Legacy DXGI shared handles (32-bit values, valid in any process)
    uint32_t texture_handles[VIDEO_TEXTURE_COUNT];

    alignas(4) std::atomic<uint32_t> handles_generation; // bumped when handles change
    alignas(4) std::atomic<uint32_t> latest_index;       // texture holding newest frame
    alignas(4) std::atomic<uint32_t> frame_counter;      // bumped after each new frame

    uint32_t active;              // 1 = plugin is actively producing frames
    uint64_t timestamp_ns;        // Timestamp of most recent frame (nanoseconds)

    uint32_t reserved[40];        // Pad (must stay <= VIDEO_HEADER_SIZE)
};
static_assert(sizeof(SharedVideoHeader) <= VIDEO_HEADER_SIZE,
              "SharedVideoHeader exceeds VIDEO_HEADER_SIZE");

// ---------------------------------------------------------------------------
// Audio shared memory header
// ---------------------------------------------------------------------------
// Layout:
//   [SharedAudioHeader]   — AUDIO_HEADER_SIZE bytes (256, padded)
//   [Ring Buffer]          — AUDIO_RING_BUFFER_SIZE bytes of float32 interleaved stereo
//
// The plugin writes audio samples to write_pos, advancing it modulo ring size.
// The helper reads from read_pos, advancing it modulo ring size.
// The audio_ready event is signaled when new audio is available.
//
// Ring buffer positions are in BYTES (not frames/samples) for simplicity.
// ---------------------------------------------------------------------------
struct SharedAudioHeader {
    uint32_t version;             // Must == PROTOCOL_VERSION
    uint32_t sample_rate;         // e.g. 48000
    uint32_t channels;            // e.g. 2 (stereo)
    uint32_t bits_per_sample;     // 32 for float32
    uint32_t format;              // 0 = IEEE float32 interleaved
    uint32_t ring_buffer_size;    // Total ring buffer size in bytes

    // Ring buffer positions (in bytes, modulo ring_buffer_size)
    alignas(4) std::atomic<uint32_t> write_pos;
    alignas(4) std::atomic<uint32_t> read_pos;

    uint32_t active;              // 1 = plugin is actively writing audio
    uint32_t reserved[23];        // Pad to AUDIO_HEADER_SIZE (256 bytes)
};
static_assert(sizeof(SharedAudioHeader) <= AUDIO_HEADER_SIZE,
              "SharedAudioHeader exceeds AUDIO_HEADER_SIZE");

// Helper to compute ring buffer data offset
inline uint64_t audioRingBufferOffset() {
    return AUDIO_HEADER_SIZE;
}

// ---------------------------------------------------------------------------
// Utility: compute available data in ring buffer (bytes)
// ---------------------------------------------------------------------------
inline uint32_t ringBufferAvailable(uint32_t write_pos, uint32_t read_pos, uint32_t size) {
    if (write_pos >= read_pos)
        return write_pos - read_pos;
    else
        return size - read_pos + write_pos;
}

// Free space in ring buffer (bytes)
inline uint32_t ringBufferFree(uint32_t write_pos, uint32_t read_pos, uint32_t size) {
    return size - ringBufferAvailable(write_pos, read_pos, size) - 1;
}

} // namespace bridge
