// ============================================================================
// bridge-controller.cpp — Bridge lifecycle orchestrator implementation
// ============================================================================

#include "bridge-controller.h"
#include "log.h"
#include <obs-module.h>
#include <filesystem>
#include <chrono>
#include <Windows.h>

// Declared in plugin-main.cpp via OBS_DECLARE_MODULE
extern "C" bool obs_module_load(void);

namespace bridge {

BridgeController::BridgeController()
{
}

BridgeController::~BridgeController()
{
    stop();
}

// ---------------------------------------------------------------------------
// Start the bridge
// ---------------------------------------------------------------------------
bool BridgeController::start(const BridgeSettings& settings)
{
    if (running_.load()) {
        bridge_log(LOG_WARNING, "Bridge already running");
        return true;
    }

    settings_ = settings;
    settings_.resolveResolution();

    bridge_log(LOG_INFO, "Starting bridge: %dx%d@%d, mode=%d",
               settings_.width, settings_.height, settings_.fps,
               static_cast<int>(settings_.video_mode));

    // Step 1: Create shared memory regions
    if (!ipc_.createSharedMemory(settings_.width, settings_.height)) {
        bridge_log(LOG_ERROR, "Failed to create shared memory");
        {
            std::lock_guard<std::mutex> lock(status_mutex_);
            status_.error_message = "Failed to create shared memory";
        }
        return false;
    }

    // Step 1b: Create the shared GPU textures and publish their handles +
    // OBS's adapter before the helper starts (it picks its GPU from them).
    if (!video_capture_.init(&ipc_, settings_.width, settings_.height, settings_.fps)) {
        bridge_log(LOG_ERROR, "Failed to create shared video textures");
        ipc_.disconnect();
        {
            std::lock_guard<std::mutex> lock(status_mutex_);
            status_.error_message = "Failed to create shared video textures";
        }
        return false;
    }

    // Step 2: Launch helper process
    if (!launchHelper()) {
        bridge_log(LOG_ERROR, "Failed to launch helper process");
        video_capture_.stop();
        ipc_.disconnect();
        {
            std::lock_guard<std::mutex> lock(status_mutex_);
            status_.error_message = "Failed to launch helper process";
        }
        return false;
    }

    // Step 3: Wait briefly for helper to start its pipe server, then connect
    // TODO: Replace fixed sleep with a retry loop
    Sleep(500);

    if (!ipc_.connectPipe()) {
        bridge_log(LOG_ERROR, "Failed to connect to helper pipe");
        terminateHelper();
        video_capture_.stop();
        ipc_.disconnect();
        {
            std::lock_guard<std::mutex> lock(status_mutex_);
            status_.error_message = "Failed to connect to helper";
        }
        return false;
    }

    // Step 4: Handshake
    if (!performHandshake()) {
        bridge_log(LOG_ERROR, "IPC handshake failed");
        terminateHelper();
        video_capture_.stop();
        ipc_.disconnect();
        {
            std::lock_guard<std::mutex> lock(status_mutex_);
            status_.error_message = "IPC handshake failed";
        }
        return false;
    }

    // Step 5: Send configuration
    if (!sendConfiguration()) {
        bridge_log(LOG_ERROR, "Failed to send configuration");
        // Non-fatal — continue anyway
    }

    // Step 6: Start video capture (renders on OBS's graphics thread, GPU only)
    bool video_ok = video_capture_.start(
        settings_.video_mode,
        settings_.scene_name.c_str(), settings_.source_name.c_str());

    if (!video_ok) {
        bridge_log(LOG_ERROR, "Failed to start video capture");
        terminateHelper();
        video_capture_.stop();
        ipc_.disconnect();
        {
            std::lock_guard<std::mutex> lock(status_mutex_);
            status_.error_message = "Failed to start video capture";
        }
        return false;
    }

    // Step 7: Start audio capture
    bool audio_ok = audio_mixer_.start(
        settings_.audio_sources,
        [this](const float* data, uint32_t frame_count) {
            // Called on OBS audio thread — write samples to shared memory
            ipc_.writeAudioSamples(data, frame_count);
        });

    if (!audio_ok) {
        bridge_log(LOG_WARNING, "Failed to start audio capture (continuing without audio)");
    }

    // Step 8: Start heartbeat thread
    heartbeat_stop_.store(false);
    heartbeat_thread_ = std::thread(&BridgeController::heartbeatLoop, this);

    running_.store(true);

    {
        std::lock_guard<std::mutex> lock(status_mutex_);
        status_.running       = true;
        status_.helper_alive  = true;
        status_.ipc_connected = true;
        status_.video_active  = video_ok;
        status_.audio_active  = audio_ok;
        status_.width         = settings_.width;
        status_.height        = settings_.height;
        status_.fps           = settings_.fps;
        status_.error_message.clear();
    }

    bridge_log(LOG_INFO, "Bridge started successfully");
    return true;
}

// ---------------------------------------------------------------------------
// Stop the bridge
// ---------------------------------------------------------------------------
void BridgeController::stop()
{
    if (!running_.load())
        return;

    bridge_log(LOG_INFO, "Stopping bridge...");

    running_.store(false);

    // Stop heartbeat thread
    heartbeat_stop_.store(true);
    if (heartbeat_thread_.joinable())
        heartbeat_thread_.join();

    // Stop capture
    video_capture_.stop();
    audio_mixer_.stop();

    // Send STOP_CAPTURE to helper
    if (ipc_.isConnected()) {
        MessageHeader stop_msg(MessageType::STOP_CAPTURE);
        ipc_.sendMessage(stop_msg);
    }

    // Send SHUTDOWN to helper
    if (ipc_.isConnected()) {
        MessageHeader shutdown_msg(MessageType::SHUTDOWN);
        ipc_.sendMessage(shutdown_msg);
    }

    // Signal shutdown event
    ipc_.signalShutdown();

    // Disconnect IPC
    ipc_.disconnect();

    // Wait for helper to exit, then force-terminate if needed
    if (helper_process_) {
        DWORD wait = WaitForSingleObject(helper_process_, 3000);
        if (wait == WAIT_TIMEOUT) {
            bridge_log(LOG_WARNING, "Helper did not exit in time, terminating");
            TerminateProcess(helper_process_, 1);
        }
        CloseHandle(helper_process_);
        helper_process_ = nullptr;
    }
    if (helper_thread_) {
        CloseHandle(helper_thread_);
        helper_thread_ = nullptr;
    }

    {
        std::lock_guard<std::mutex> lock(status_mutex_);
        status_ = BridgeStatus{}; // reset
    }

    bridge_log(LOG_INFO, "Bridge stopped");
}

// ---------------------------------------------------------------------------
// Get status
// ---------------------------------------------------------------------------
BridgeStatus BridgeController::getStatus() const
{
    BridgeStatus s;
    {
        std::lock_guard<std::mutex> lock(status_mutex_);
        s = status_;
    }
    if (s.running) {
        s.frames_sent    = static_cast<uint32_t>(video_capture_.framesRendered());
        s.frames_dropped = static_cast<uint32_t>(video_capture_.framesDropped());
    }
    return s;
}

void BridgeController::setStatusCallback(StatusCallback callback)
{
    std::lock_guard<std::mutex> lock(callback_mutex_);
    status_callback_ = std::move(callback);
}

// ---------------------------------------------------------------------------
// Launch helper process
// ---------------------------------------------------------------------------
bool BridgeController::launchHelper()
{
    std::wstring helper_path = findHelperPath();
    if (helper_path.empty()) {
        bridge_log(LOG_ERROR, "Could not find helper executable");
        return false;
    }

    bridge_log(LOG_INFO, "Launching helper: %ls", helper_path.c_str());

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};

    // Launch the helper as a normal process
    // Command line: just the exe path for now
    std::wstring cmd = L"\"" + helper_path + L"\"";

    if (!CreateProcessW(
            helper_path.c_str(),
            cmd.data(),  // mutable command line
            nullptr, nullptr,
            FALSE,       // don't inherit handles
            0,           // creation flags
            nullptr,     // environment
            nullptr,     // working directory
            &si, &pi)) {
        bridge_log(LOG_ERROR, "CreateProcess failed: %lu", GetLastError());
        return false;
    }

    helper_process_ = pi.hProcess;
    helper_thread_  = pi.hThread;

    bridge_log(LOG_INFO, "Helper launched (PID %lu)", pi.dwProcessId);
    return true;
}

void BridgeController::terminateHelper()
{
    if (helper_process_) {
        ipc_.signalShutdown();
        DWORD wait = WaitForSingleObject(helper_process_, 1000);
        if (wait == WAIT_TIMEOUT) {
            TerminateProcess(helper_process_, 1);
        }
        CloseHandle(helper_process_);
        helper_process_ = nullptr;
    }
    if (helper_thread_) {
        CloseHandle(helper_thread_);
        helper_thread_ = nullptr;
    }
}

bool BridgeController::isHelperAlive() const
{
    if (!helper_process_)
        return false;
    DWORD exit_code = 0;
    if (!GetExitCodeProcess(helper_process_, &exit_code))
        return false;
    return exit_code == STILL_ACTIVE;
}

// ---------------------------------------------------------------------------
// IPC handshake
// ---------------------------------------------------------------------------
bool BridgeController::performHandshake()
{
    HelloPayload hello;
    hello.plugin_pid = GetCurrentProcessId();

    MessageHeader msg(MessageType::HELLO, sizeof(hello));
    if (!ipc_.sendMessage(msg, &hello)) {
        bridge_log(LOG_ERROR, "Failed to send HELLO");
        return false;
    }

    // Wait for HELLO_ACK (with timeout)
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(PIPE_TIMEOUT_MS);
    while (std::chrono::steady_clock::now() < deadline) {
        MessageHeader reply;
        HelloAckPayload ack;
        if (ipc_.receiveMessage(reply, &ack, sizeof(ack))) {
            if (reply.type == MessageType::HELLO_ACK) {
                if (ack.protocol_version != PROTOCOL_VERSION) {
                    bridge_log(LOG_ERROR, "Protocol version mismatch: plugin=%u, helper=%u",
                               PROTOCOL_VERSION, ack.protocol_version);
                    return false;
                }
                bridge_log(LOG_INFO, "Handshake complete (helper PID %u)", ack.helper_pid);
                return true;
            }
        }
        Sleep(50);
    }

    bridge_log(LOG_ERROR, "Handshake timed out waiting for HELLO_ACK");
    return false;
}

// ---------------------------------------------------------------------------
// Send configuration
// ---------------------------------------------------------------------------
bool BridgeController::sendConfiguration()
{
    ConfigurePayload config;
    config.video_mode       = settings_.video_mode;
    config.resolution_preset = settings_.resolution;
    config.width            = settings_.width;
    config.height           = settings_.height;
    config.fps              = settings_.fps;
    config.audio_channels   = AUDIO_CHANNELS;
    config.audio_sample_rate = AUDIO_SAMPLE_RATE;

    if (!settings_.scene_name.empty()) {
        strncpy_s(config.scene_name, settings_.scene_name.c_str(), _TRUNCATE);
    }
    if (!settings_.source_name.empty()) {
        strncpy_s(config.source_name, settings_.source_name.c_str(), _TRUNCATE);
    }
    if (!settings_.audio_device_name.empty()) {
        strncpy_s(config.audio_device_name, settings_.audio_device_name.c_str(), _TRUNCATE);
    }

    MessageHeader msg(MessageType::CONFIGURE, sizeof(config));
    return ipc_.sendMessage(msg, &config);
}

// ---------------------------------------------------------------------------
// Heartbeat loop (background thread)
// ---------------------------------------------------------------------------
void BridgeController::heartbeatLoop()
{
    bridge_log(LOG_DEBUG, "Heartbeat thread started");

    while (!heartbeat_stop_.load()) {
        Sleep(HEARTBEAT_INTERVAL_MS);

        if (heartbeat_stop_.load())
            break;

        // Check if helper is still alive
        if (!isHelperAlive()) {
            bridge_log(LOG_WARNING, "Helper process exited unexpectedly");
            {
                std::lock_guard<std::mutex> lock(status_mutex_);
                status_.helper_alive = false;
                status_.error_message = "Helper process exited";
            }
            // Notify UI
            {
                std::lock_guard<std::mutex> lock(callback_mutex_);
                if (status_callback_) {
                    status_callback_(getStatus());
                }
            }
            break;
        }

        // Send heartbeat ping
        if (ipc_.isConnected()) {
            MessageHeader ping(MessageType::HEARTBEAT_PING);
            ipc_.sendMessage(ping);

            // Try to read any pending status updates
            MessageHeader reply;
            StatusPayload status_update;
            while (ipc_.receiveMessage(reply, &status_update, sizeof(status_update))) {
                if (reply.type == MessageType::STATUS_UPDATE) {
                    std::lock_guard<std::mutex> lock(status_mutex_);
                    // TODO: Update status from helper's report
                }
            }
        }

        // Notify UI of current status
        {
            std::lock_guard<std::mutex> lock(callback_mutex_);
            if (status_callback_) {
                status_callback_(getStatus());
            }
        }
    }

    bridge_log(LOG_DEBUG, "Heartbeat thread exiting");
}

// ---------------------------------------------------------------------------
// Find helper executable
// ---------------------------------------------------------------------------
std::wstring BridgeController::findHelperPath()
{
    // Strategy 1: Use obs_module_file to get the module's data path
    char* module_path = obs_module_file(HELPER_EXE_NAME_A);
    if (module_path) {
        std::wstring result = std::filesystem::path(module_path).wstring();
        bfree(module_path);
        if (std::filesystem::exists(result)) {
            bridge_log(LOG_INFO, "Helper found via obs_module_file");
            return result;
        }
    }

    // Strategy 2: Find helper next to our own DLL using GetModuleHandleEx
    HMODULE hmod = nullptr;
    if (GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&obs_module_load),
            &hmod) && hmod) {
        wchar_t dll_path[MAX_PATH] = {};
        if (GetModuleFileNameW(hmod, dll_path, MAX_PATH) > 0) {
            std::filesystem::path plugin_dir = std::filesystem::path(dll_path).parent_path();
            std::filesystem::path helper = plugin_dir / HELPER_EXE_NAME;
            if (std::filesystem::exists(helper)) {
                bridge_log(LOG_INFO, "Helper found next to plugin DLL: %ls", helper.wstring().c_str());
                return helper.wstring();
            }
            bridge_log(LOG_WARNING, "Helper not found at %ls", helper.wstring().c_str());
        }
    }

    // Strategy 3: Check current working directory
    {
        std::filesystem::path helper = std::filesystem::current_path() / HELPER_EXE_NAME;
        if (std::filesystem::exists(helper)) {
            bridge_log(LOG_INFO, "Helper found in CWD");
            return helper.wstring();
        }
    }

    bridge_log(LOG_ERROR, "Could not find helper executable '%s'", HELPER_EXE_NAME);
    return L"";
}

} // namespace bridge
