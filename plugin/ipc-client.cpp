// ============================================================================
// ipc-client.cpp — IPC client implementation (plugin side)
// ============================================================================

#include "ipc-client.h"
#include "log.h"
#include <cassert>

namespace bridge {

IPCClient::IPCClient()
{
}

IPCClient::~IPCClient()
{
    disconnect();
}

// ---------------------------------------------------------------------------
// Create shared memory regions + events
// ---------------------------------------------------------------------------
bool IPCClient::createSharedMemory(uint32_t video_width, uint32_t video_height)
{
    video_width_  = video_width;
    video_height_ = video_height;

    // ---- Video shared memory ----
    uint64_t video_size = videoShmemSize(video_width, video_height);
    LARGE_INTEGER li;
    li.QuadPart = static_cast<LONGLONG>(video_size);

    video_mapping_ = CreateFileMappingW(
        INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
        li.HighPart, li.LowPart, VIDEO_SHMEM_NAME);
    if (!video_mapping_) {
        bridge_log(LOG_ERROR, "Failed to create video shared memory: %lu", GetLastError());
        return false;
    }

    video_view_ = MapViewOfFile(video_mapping_, FILE_MAP_ALL_ACCESS, 0, 0, 0);
    if (!video_view_) {
        bridge_log(LOG_ERROR, "Failed to map video shared memory: %lu", GetLastError());
        return false;
    }

    // Initialize video header
    auto* vhdr = reinterpret_cast<SharedVideoHeader*>(video_view_);
    memset(vhdr, 0, VIDEO_HEADER_SIZE);
    vhdr->version = PROTOCOL_VERSION;
    vhdr->width   = video_width;
    vhdr->height  = video_height;
    vhdr->stride  = video_width * BYTES_PER_PIXEL;
    vhdr->format  = 0; // BGRA
    vhdr->write_index.store(0, std::memory_order_release);
    vhdr->active  = 0;

    // Video ready event (auto-reset)
    video_event_ = CreateEventW(nullptr, FALSE, FALSE, VIDEO_EVENT_NAME);
    if (!video_event_) {
        bridge_log(LOG_ERROR, "Failed to create video event: %lu", GetLastError());
        return false;
    }

    // ---- Audio shared memory ----
    LARGE_INTEGER ali;
    ali.QuadPart = static_cast<LONGLONG>(AUDIO_SHMEM_SIZE);

    audio_mapping_ = CreateFileMappingW(
        INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
        ali.HighPart, ali.LowPart, AUDIO_SHMEM_NAME);
    if (!audio_mapping_) {
        bridge_log(LOG_ERROR, "Failed to create audio shared memory: %lu", GetLastError());
        return false;
    }

    audio_view_ = MapViewOfFile(audio_mapping_, FILE_MAP_ALL_ACCESS, 0, 0, 0);
    if (!audio_view_) {
        bridge_log(LOG_ERROR, "Failed to map audio shared memory: %lu", GetLastError());
        return false;
    }

    // Initialize audio header
    auto* ahdr = reinterpret_cast<SharedAudioHeader*>(audio_view_);
    memset(ahdr, 0, AUDIO_HEADER_SIZE);
    ahdr->version          = PROTOCOL_VERSION;
    ahdr->sample_rate      = AUDIO_SAMPLE_RATE;
    ahdr->channels         = AUDIO_CHANNELS;
    ahdr->bits_per_sample  = 32;
    ahdr->format           = 0; // float32 interleaved
    ahdr->ring_buffer_size = AUDIO_RING_BUFFER_SIZE;
    ahdr->write_pos.store(0, std::memory_order_release);
    ahdr->read_pos.store(0, std::memory_order_release);
    ahdr->active           = 0;

    // Audio ready event (auto-reset)
    audio_event_ = CreateEventW(nullptr, FALSE, FALSE, AUDIO_EVENT_NAME);
    if (!audio_event_) {
        bridge_log(LOG_ERROR, "Failed to create audio event: %lu", GetLastError());
        return false;
    }

    // ---- Shutdown event (manual-reset) ----
    shutdown_event_ = CreateEventW(nullptr, TRUE, FALSE, SHUTDOWN_EVENT_NAME);
    if (!shutdown_event_) {
        bridge_log(LOG_ERROR, "Failed to create shutdown event: %lu", GetLastError());
        return false;
    }

    bridge_log(LOG_INFO, "Shared memory created: video=%dx%d (%.1f MB), audio ring=%u bytes",
               video_width, video_height,
               static_cast<double>(video_size) / (1024.0 * 1024.0),
               AUDIO_RING_BUFFER_SIZE);
    return true;
}

// ---------------------------------------------------------------------------
// Named pipe connection
// ---------------------------------------------------------------------------
bool IPCClient::connectPipe()
{
    // The helper creates the pipe server; we connect as client.
    pipe_ = CreateFileW(
        PIPE_NAME,
        GENERIC_READ | GENERIC_WRITE,
        0, nullptr,
        OPEN_EXISTING,
        0, nullptr);

    if (pipe_ == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        if (err == ERROR_PIPE_BUSY) {
            // Try waiting briefly
            if (!WaitNamedPipeW(PIPE_NAME, PIPE_TIMEOUT_MS)) {
                bridge_log(LOG_ERROR, "Pipe busy and wait timed out");
                return false;
            }
            pipe_ = CreateFileW(PIPE_NAME, GENERIC_READ | GENERIC_WRITE,
                                0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (pipe_ == INVALID_HANDLE_VALUE) {
                bridge_log(LOG_ERROR, "Failed to connect pipe after wait: %lu", GetLastError());
                return false;
            }
        } else {
            bridge_log(LOG_ERROR, "Failed to connect pipe: %lu", err);
            return false;
        }
    }

    // Set pipe to message mode
    DWORD mode = PIPE_READMODE_MESSAGE;
    SetNamedPipeHandleState(pipe_, &mode, nullptr, nullptr);

    bridge_log(LOG_INFO, "Connected to helper pipe");
    return true;
}

// ---------------------------------------------------------------------------
// Send / Receive messages over pipe
// ---------------------------------------------------------------------------
bool IPCClient::sendMessage(const MessageHeader& header, const void* payload)
{
    if (pipe_ == INVALID_HANDLE_VALUE)
        return false;

    DWORD written = 0;

    // Write header
    if (!WriteFile(pipe_, &header, sizeof(header), &written, nullptr) ||
        written != sizeof(header)) {
        bridge_log(LOG_ERROR, "Failed to write message header: %lu", GetLastError());
        return false;
    }

    // Write payload if present
    if (header.payload_size > 0 && payload) {
        if (!WriteFile(pipe_, payload, header.payload_size, &written, nullptr) ||
            written != header.payload_size) {
            bridge_log(LOG_ERROR, "Failed to write message payload: %lu", GetLastError());
            return false;
        }
    }

    return true;
}

bool IPCClient::receiveMessage(MessageHeader& header, void* payload, uint32_t payload_buf_size)
{
    if (pipe_ == INVALID_HANDLE_VALUE)
        return false;

    // Peek first to avoid blocking
    DWORD available = 0;
    if (!PeekNamedPipe(pipe_, nullptr, 0, nullptr, &available, nullptr) || available == 0)
        return false;

    DWORD read = 0;
    if (!ReadFile(pipe_, &header, sizeof(header), &read, nullptr) ||
        read != sizeof(header)) {
        return false;
    }

    if (header.payload_size > 0) {
        uint32_t to_read = (header.payload_size < payload_buf_size)
                               ? header.payload_size : payload_buf_size;
        if (payload && to_read > 0) {
            if (!ReadFile(pipe_, payload, to_read, &read, nullptr))
                return false;
        }
        // Drain any remaining payload bytes we couldn't fit
        if (header.payload_size > payload_buf_size) {
            uint32_t remaining = header.payload_size - payload_buf_size;
            char drain[256];
            while (remaining > 0) {
                DWORD chunk = (remaining < sizeof(drain)) ? remaining : sizeof(drain);
                ReadFile(pipe_, drain, chunk, &read, nullptr);
                remaining -= read;
            }
        }
    }

    return true;
}

// ---------------------------------------------------------------------------
// Disconnect and cleanup
// ---------------------------------------------------------------------------
void IPCClient::disconnect()
{
    if (pipe_ != INVALID_HANDLE_VALUE) {
        CloseHandle(pipe_);
        pipe_ = INVALID_HANDLE_VALUE;
        bridge_log(LOG_INFO, "Pipe disconnected");
    }

    if (video_view_) {
        // Mark inactive before unmapping
        auto* vhdr = reinterpret_cast<SharedVideoHeader*>(video_view_);
        vhdr->active = 0;
        UnmapViewOfFile(video_view_);
        video_view_ = nullptr;
    }
    if (video_mapping_) { CloseHandle(video_mapping_); video_mapping_ = nullptr; }
    if (video_event_)   { CloseHandle(video_event_);   video_event_   = nullptr; }

    if (audio_view_) {
        auto* ahdr = reinterpret_cast<SharedAudioHeader*>(audio_view_);
        ahdr->active = 0;
        UnmapViewOfFile(audio_view_);
        audio_view_ = nullptr;
    }
    if (audio_mapping_) { CloseHandle(audio_mapping_); audio_mapping_ = nullptr; }
    if (audio_event_)   { CloseHandle(audio_event_);   audio_event_   = nullptr; }

    if (shutdown_event_) { CloseHandle(shutdown_event_); shutdown_event_ = nullptr; }
}

bool IPCClient::isConnected() const
{
    return pipe_ != INVALID_HANDLE_VALUE;
}

// ---------------------------------------------------------------------------
// Write a video frame to shared memory
// ---------------------------------------------------------------------------
bool IPCClient::writeVideoFrame(const uint8_t* data, uint32_t width, uint32_t height,
                                uint32_t stride, uint64_t timestamp_ns)
{
    if (!video_view_ || !video_event_)
        return false;

    auto* vhdr = reinterpret_cast<SharedVideoHeader*>(video_view_);

    // Validate dimensions fit our allocated buffer
    if (width > MAX_WIDTH || height > MAX_HEIGHT)
        return false;

    // Write to the back buffer (opposite of current write_index)
    uint32_t back = vhdr->write_index.load(std::memory_order_acquire) ^ 1;

    uint64_t frame_offset = videoFrameOffset(back, video_width_, video_height_);
    uint8_t* dest = reinterpret_cast<uint8_t*>(video_view_) + frame_offset;

    uint32_t dest_stride = width * BYTES_PER_PIXEL;

    // Copy row-by-row in case source stride differs
    if (stride == dest_stride) {
        memcpy(dest, data, static_cast<size_t>(dest_stride) * height);
    } else {
        uint32_t copy_width = (stride < dest_stride) ? stride : dest_stride;
        for (uint32_t y = 0; y < height; y++) {
            memcpy(dest + y * dest_stride, data + y * stride, copy_width);
        }
    }

    // Update header with new frame info
    vhdr->width   = width;
    vhdr->height  = height;
    vhdr->stride  = dest_stride;
    vhdr->fps     = 0; // TODO: track actual FPS
    vhdr->timestamp_ns = timestamp_ns;
    vhdr->frame_counter = ++frame_counter_;
    vhdr->active  = 1;

    // Flip the write index — reader will now see the new frame
    vhdr->write_index.store(back, std::memory_order_release);

    // Signal the helper that a new frame is ready
    SetEvent(video_event_);

    return true;
}

// ---------------------------------------------------------------------------
// Write audio samples to ring buffer
// ---------------------------------------------------------------------------
bool IPCClient::writeAudioSamples(const float* data, uint32_t frame_count)
{
    if (!audio_view_ || !audio_event_)
        return false;

    auto* ahdr = reinterpret_cast<SharedAudioHeader*>(audio_view_);
    uint8_t* ring = reinterpret_cast<uint8_t*>(audio_view_) + audioRingBufferOffset();

    uint32_t byte_count = frame_count * AUDIO_CHANNELS * AUDIO_BYTES_PER_SAMPLE;
    uint32_t ring_size  = ahdr->ring_buffer_size;

    uint32_t wp = ahdr->write_pos.load(std::memory_order_acquire);
    uint32_t rp = ahdr->read_pos.load(std::memory_order_acquire);
    uint32_t free_space = ringBufferFree(wp, rp, ring_size);

    if (byte_count > free_space) {
        // Drop samples if buffer is full — prefer dropping audio over blocking
        return false;
    }

    const uint8_t* src = reinterpret_cast<const uint8_t*>(data);

    // Write with wrap-around
    uint32_t first_chunk = ring_size - wp;
    if (first_chunk >= byte_count) {
        memcpy(ring + wp, src, byte_count);
    } else {
        memcpy(ring + wp, src, first_chunk);
        memcpy(ring, src + first_chunk, byte_count - first_chunk);
    }

    // Advance write position
    uint32_t new_wp = (wp + byte_count) % ring_size;
    ahdr->write_pos.store(new_wp, std::memory_order_release);
    ahdr->active = 1;

    // Signal helper
    SetEvent(audio_event_);

    return true;
}

// ---------------------------------------------------------------------------
// Signal shutdown
// ---------------------------------------------------------------------------
void IPCClient::signalShutdown()
{
    if (shutdown_event_) {
        bridge_log(LOG_INFO, "Signaling helper to shut down");
        SetEvent(shutdown_event_);
    }
}

} // namespace bridge
