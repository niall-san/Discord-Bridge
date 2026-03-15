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
// Layout:
//   [SharedVideoHeader]   — VIDEO_HEADER_SIZE bytes (256, padded)
//   [Frame Buffer 0]      — width * height * 4 bytes
//   [Frame Buffer 1]      — width * height * 4 bytes
//
// The plugin writes to the buffer at index (write_index ^ 1), then flips
// write_index. The helper reads from the buffer at write_index.
// The video_ready event is signaled after each flip.
// ---------------------------------------------------------------------------
struct SharedVideoHeader {
    uint32_t version;             // Must == PROTOCOL_VERSION
    uint32_t width;               // Current frame width in pixels
    uint32_t height;              // Current frame height in pixels
    uint32_t stride;              // Bytes per row (normally width * 4 for BGRA)
    uint32_t format;              // Pixel format: 0 = BGRA8888
    uint32_t fps;                 // Target frames per second

    // Double-buffer control
    // The writer (plugin) updates write_index atomically after writing a frame.
    // The reader (helper) reads from frame buffer[write_index].
    alignas(4) std::atomic<uint32_t> write_index;   // 0 or 1
    uint32_t frame_counter;       // Incremented by plugin on each new frame

    uint64_t timestamp_ns;        // Timestamp of most recent frame (nanoseconds)

    uint32_t active;              // 1 = plugin is actively writing frames
    uint32_t reserved[25];        // Pad to VIDEO_HEADER_SIZE (256 bytes)
};
static_assert(sizeof(SharedVideoHeader) <= VIDEO_HEADER_SIZE,
              "SharedVideoHeader exceeds VIDEO_HEADER_SIZE");

// Helpers to compute offsets into video shared memory
inline uint64_t videoFrameOffset(uint32_t buffer_index, uint32_t width, uint32_t height) {
    uint64_t frame_size = static_cast<uint64_t>(width) * height * BYTES_PER_PIXEL;
    return VIDEO_HEADER_SIZE + (static_cast<uint64_t>(buffer_index) * frame_size);
}

inline uint64_t videoFrameSize(uint32_t width, uint32_t height) {
    return static_cast<uint64_t>(width) * height * BYTES_PER_PIXEL;
}

inline uint64_t videoShmemSize(uint32_t width, uint32_t height) {
    return VIDEO_HEADER_SIZE + (videoFrameSize(width, height) * 2);
}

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
