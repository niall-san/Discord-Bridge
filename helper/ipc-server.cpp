// ============================================================================
// ipc-server.cpp — IPC server implementation (helper side)
// ============================================================================

#include "ipc-server.h"
#include "log.h"
#include <cassert>

namespace helper {

IPCServer::IPCServer()
{
}

IPCServer::~IPCServer()
{
    shutdown();
}

// ---------------------------------------------------------------------------
// Set handlers
// ---------------------------------------------------------------------------
void IPCServer::setVideoHandler(VideoFrameHandler handler)
{
    video_handler_ = std::move(handler);
}

void IPCServer::setAudioHandler(AudioDataHandler handler)
{
    audio_handler_ = std::move(handler);
}

void IPCServer::setControlHandler(ControlHandler handler)
{
    control_handler_ = std::move(handler);
}

// ---------------------------------------------------------------------------
// Start pipe server
// ---------------------------------------------------------------------------
bool IPCServer::startPipeServer()
{
    // Create named pipe (server side)
    pipe_ = CreateNamedPipeW(
        bridge::PIPE_NAME,
        PIPE_ACCESS_DUPLEX,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
        1,                            // max instances
        bridge::PIPE_BUFFER_SIZE,     // output buffer
        bridge::PIPE_BUFFER_SIZE,     // input buffer
        bridge::PIPE_TIMEOUT_MS,      // default timeout
        nullptr);                     // security

    if (pipe_ == INVALID_HANDLE_VALUE) {
        HLOG_ERROR("CreateNamedPipe failed: %lu", GetLastError());
        return false;
    }

    running_.store(true);

    // Start pipe thread — waits for client connection
    pipe_thread_ = std::thread(&IPCServer::pipeServerLoop, this);

    HLOG_INFO("Pipe server started");
    return true;
}

// ---------------------------------------------------------------------------
// Open shared memory
// ---------------------------------------------------------------------------
bool IPCServer::openSharedMemory()
{
    // Open video shared memory (created by plugin)
    video_mapping_ = OpenFileMappingW(FILE_MAP_READ, FALSE, bridge::VIDEO_SHMEM_NAME);
    if (!video_mapping_) {
        HLOG_ERROR("Failed to open video shared memory: %lu", GetLastError());
        return false;
    }

    video_view_ = MapViewOfFile(video_mapping_, FILE_MAP_READ, 0, 0, 0);
    if (!video_view_) {
        HLOG_ERROR("Failed to map video shared memory: %lu", GetLastError());
        return false;
    }

    // Open video event
    video_event_ = OpenEventW(SYNCHRONIZE, FALSE, bridge::VIDEO_EVENT_NAME);
    if (!video_event_) {
        HLOG_ERROR("Failed to open video event: %lu", GetLastError());
        return false;
    }

    // Open audio shared memory (read-write so helper can update read_pos)
    audio_mapping_ = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, bridge::AUDIO_SHMEM_NAME);
    if (!audio_mapping_) {
        HLOG_ERROR("Failed to open audio shared memory: %lu", GetLastError());
        return false;
    }

    audio_view_ = MapViewOfFile(audio_mapping_, FILE_MAP_ALL_ACCESS, 0, 0, 0);
    if (!audio_view_) {
        HLOG_ERROR("Failed to map audio shared memory: %lu", GetLastError());
        return false;
    }

    // Open audio event
    audio_event_ = OpenEventW(SYNCHRONIZE, FALSE, bridge::AUDIO_EVENT_NAME);
    if (!audio_event_) {
        HLOG_ERROR("Failed to open audio event: %lu", GetLastError());
        return false;
    }

    // Open shutdown event
    shutdown_event_ = OpenEventW(SYNCHRONIZE, FALSE, bridge::SHUTDOWN_EVENT_NAME);
    if (!shutdown_event_) {
        HLOG_WARNING("Failed to open shutdown event: %lu (non-fatal)", GetLastError());
        // Non-fatal — we can still detect shutdown via pipe disconnect
    }

    HLOG_INFO("Shared memory opened successfully");
    return true;
}

// ---------------------------------------------------------------------------
// Adapter LUID
// ---------------------------------------------------------------------------
bool IPCServer::readAdapterLuid(LUID& luid) const
{
    if (!video_view_) return false;
    auto* vhdr = reinterpret_cast<const bridge::SharedVideoHeader*>(video_view_);
    if (vhdr->version != bridge::PROTOCOL_VERSION) {
        HLOG_ERROR("Video header version %u != expected %u (plugin/helper mismatch)",
                   vhdr->version, bridge::PROTOCOL_VERSION);
        return false;
    }
    if (vhdr->adapter_luid_low == 0 && vhdr->adapter_luid_high == 0)
        return false;
    luid.LowPart  = vhdr->adapter_luid_low;
    luid.HighPart = vhdr->adapter_luid_high;
    return true;
}

// ---------------------------------------------------------------------------
// Start reader threads
// ---------------------------------------------------------------------------
bool IPCServer::startReadThreads()
{
    if (!video_view_ || !audio_view_) {
        HLOG_ERROR("Cannot start read threads — shared memory not open");
        return false;
    }

    video_thread_ = std::thread(&IPCServer::videoReaderLoop, this);
    audio_thread_ = std::thread(&IPCServer::audioReaderLoop, this);

    HLOG_INFO("Read threads started");
    return true;
}

// ---------------------------------------------------------------------------
// Shutdown
// ---------------------------------------------------------------------------
void IPCServer::shutdown()
{
    HLOG_INFO("IPC server shutting down");
    running_.store(false);

    // Signal events to wake up threads
    if (video_event_) SetEvent(video_event_);
    if (audio_event_) SetEvent(audio_event_);

    // Cancel blocking pipe operations
    if (pipe_ != INVALID_HANDLE_VALUE) {
        // Disconnect the pipe to break ConnectNamedPipe wait
        DisconnectNamedPipe(pipe_);
    }

    // Join threads
    if (pipe_thread_.joinable()) pipe_thread_.join();
    if (video_thread_.joinable()) video_thread_.join();
    if (audio_thread_.joinable()) audio_thread_.join();

    // Cleanup handles
    if (video_view_) { UnmapViewOfFile(video_view_); video_view_ = nullptr; }
    if (video_mapping_) { CloseHandle(video_mapping_); video_mapping_ = nullptr; }
    if (video_event_) { CloseHandle(video_event_); video_event_ = nullptr; }

    if (audio_view_) { UnmapViewOfFile(audio_view_); audio_view_ = nullptr; }
    if (audio_mapping_) { CloseHandle(audio_mapping_); audio_mapping_ = nullptr; }
    if (audio_event_) { CloseHandle(audio_event_); audio_event_ = nullptr; }

    if (shutdown_event_) { CloseHandle(shutdown_event_); shutdown_event_ = nullptr; }

    if (pipe_ != INVALID_HANDLE_VALUE) {
        CloseHandle(pipe_);
        pipe_ = INVALID_HANDLE_VALUE;
    }

    connected_.store(false);
    HLOG_INFO("IPC server shut down");
}

bool IPCServer::isConnected() const
{
    return connected_.load();
}

// ---------------------------------------------------------------------------
// Send message to plugin
// ---------------------------------------------------------------------------
bool IPCServer::sendMessage(const bridge::MessageHeader& header, const void* payload)
{
    if (pipe_ == INVALID_HANDLE_VALUE || !connected_.load())
        return false;

    DWORD written = 0;
    if (!WriteFile(pipe_, &header, sizeof(header), &written, nullptr))
        return false;

    if (header.payload_size > 0 && payload) {
        if (!WriteFile(pipe_, payload, header.payload_size, &written, nullptr))
            return false;
    }

    return true;
}

// ---------------------------------------------------------------------------
// Pipe server thread
// ---------------------------------------------------------------------------
void IPCServer::pipeServerLoop()
{
    HLOG_INFO("Pipe server thread: waiting for client...");

    // Wait for the plugin to connect
    BOOL ok = ConnectNamedPipe(pipe_, nullptr);
    if (!ok && GetLastError() != ERROR_PIPE_CONNECTED) {
        if (running_.load()) {
            HLOG_ERROR("ConnectNamedPipe failed: %lu", GetLastError());
        }
        return;
    }

    connected_.store(true);
    HLOG_INFO("Plugin connected to pipe");

    // Read control messages
    while (running_.load()) {
        bridge::MessageHeader header;
        DWORD read = 0;

        BOOL result = ReadFile(pipe_, &header, sizeof(header), &read, nullptr);
        if (!result || read != sizeof(header)) {
            DWORD err = GetLastError();
            if (err == ERROR_BROKEN_PIPE || err == ERROR_PIPE_NOT_CONNECTED) {
                HLOG_INFO("Plugin disconnected from pipe");
            } else if (running_.load()) {
                HLOG_ERROR("Pipe read error: %lu", err);
            }
            break;
        }

        // Read payload if present
        std::vector<uint8_t> payload;
        if (header.payload_size > 0) {
            payload.resize(header.payload_size);
            if (!ReadFile(pipe_, payload.data(), header.payload_size, &read, nullptr) ||
                read != header.payload_size) {
                HLOG_ERROR("Failed to read payload");
                break;
            }
        }

        // Handle built-in messages
        switch (header.type) {
        case bridge::MessageType::HELLO: {
            HLOG_INFO("Received HELLO from plugin");
            // Send HELLO_ACK
            bridge::HelloAckPayload ack;
            ack.helper_pid = GetCurrentProcessId();
            bridge::MessageHeader reply(bridge::MessageType::HELLO_ACK, sizeof(ack));
            sendMessage(reply, &ack);
            break;
        }

        case bridge::MessageType::HEARTBEAT_PING: {
            bridge::MessageHeader pong(bridge::MessageType::HEARTBEAT_PONG);
            sendMessage(pong);
            break;
        }

        case bridge::MessageType::SHUTDOWN:
            HLOG_INFO("Received SHUTDOWN from plugin");
            running_.store(false);
            PostQuitMessage(0);  // Signal main message loop to exit
            break;

        default:
            // Forward to control handler
            if (control_handler_) {
                control_handler_(header, payload.empty() ? nullptr : payload.data());
            }
            break;
        }
    }

    connected_.store(false);
    DisconnectNamedPipe(pipe_);
    HLOG_INFO("Pipe server thread exiting");
}

// ---------------------------------------------------------------------------
// Video reader thread
// ---------------------------------------------------------------------------
void IPCServer::videoReaderLoop()
{
    HLOG_INFO("Video reader thread started");

    HANDLE wait_handles[2] = { video_event_, nullptr };
    int handle_count = 1;
    if (shutdown_event_) {
        wait_handles[1] = shutdown_event_;
        handle_count = 2;
    }

    while (running_.load()) {
        DWORD wait = WaitForMultipleObjects(handle_count, wait_handles, FALSE, 100);

        if (!running_.load()) break;

        // Check for shutdown event
        if (handle_count == 2 && wait == WAIT_OBJECT_0 + 1) {
            HLOG_INFO("Shutdown event signaled");
            running_.store(false);
            PostQuitMessage(0);
            break;
        }

        if (wait == WAIT_OBJECT_0 || wait == WAIT_TIMEOUT) {
            const VideoFrameInfo* frame = nullptr;
            VideoFrameInfo info = {};

            auto* vhdr = reinterpret_cast<const bridge::SharedVideoHeader*>(video_view_);
            uint32_t counter = vhdr->frame_counter.load(std::memory_order_acquire);

            if (vhdr->version == bridge::PROTOCOL_VERSION && vhdr->active &&
                counter != last_frame_counter_) {
                last_frame_counter_ = counter;

                info.generation    = vhdr->handles_generation.load(std::memory_order_acquire);
                info.texture_count = vhdr->texture_count;
                if (info.texture_count > bridge::VIDEO_TEXTURE_COUNT)
                    info.texture_count = 0;
                for (uint32_t i = 0; i < info.texture_count; i++)
                    info.handles[i] = vhdr->texture_handles[i];
                info.index = vhdr->latest_index.load(std::memory_order_acquire);

                if (info.texture_count > 0 && info.index < info.texture_count)
                    frame = &info;
            }

            if (video_handler_)
                video_handler_(frame);
        }
    }

    HLOG_INFO("Video reader thread exiting");
}

// ---------------------------------------------------------------------------
// Audio reader thread
// ---------------------------------------------------------------------------
void IPCServer::audioReaderLoop()
{
    HLOG_INFO("Audio reader thread started");

    while (running_.load()) {
        DWORD wait = WaitForSingleObject(audio_event_, 100);

        if (!running_.load()) break;

        if (wait == WAIT_OBJECT_0 || wait == WAIT_TIMEOUT) {
            auto* ahdr = reinterpret_cast<const bridge::SharedAudioHeader*>(audio_view_);

            if (ahdr->version != bridge::PROTOCOL_VERSION) continue;
            if (!ahdr->active) continue;

            uint32_t ring_size = ahdr->ring_buffer_size;
            uint32_t wp = ahdr->write_pos.load(std::memory_order_acquire);
            uint32_t rp = ahdr->read_pos.load(std::memory_order_acquire);

            uint32_t available = bridge::ringBufferAvailable(wp, rp, ring_size);
            if (available == 0) continue;

            // Read available audio data
            const uint8_t* ring = reinterpret_cast<const uint8_t*>(audio_view_)
                                  + bridge::audioRingBufferOffset();

            // Allocate temp buffer and copy with wrap-around
            std::vector<float> samples(available / sizeof(float));
            uint32_t first_chunk = ring_size - rp;

            if (first_chunk >= available) {
                memcpy(samples.data(), ring + rp, available);
            } else {
                memcpy(samples.data(), ring + rp, first_chunk);
                memcpy(reinterpret_cast<uint8_t*>(samples.data()) + first_chunk,
                       ring, available - first_chunk);
            }

            uint32_t frame_count = (uint32_t)samples.size() / bridge::AUDIO_CHANNELS;

            if (audio_handler_ && frame_count > 0) {
                audio_handler_(samples.data(), frame_count);
            }

            // Advance read position so plugin knows we consumed this data
            auto* ahdr_mut = reinterpret_cast<bridge::SharedAudioHeader*>(audio_view_);
            uint32_t new_rp = (rp + available) % ring_size;
            ahdr_mut->read_pos.store(new_rp, std::memory_order_release);
        }
    }

    HLOG_INFO("Audio reader thread exiting");
}

} // namespace helper
