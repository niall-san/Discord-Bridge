#pragma once
// ============================================================================
// bridge-controller.h — Bridge lifecycle orchestrator
// ============================================================================
// Coordinates all bridge components: launches the helper, establishes IPC,
// starts video/audio capture, monitors health, and handles shutdown.
// ============================================================================

#include "settings.h"
#include "ipc-client.h"
#include "obs-video-capture.h"
#include "obs-audio-mixer.h"
#include "bridge_protocol.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <atomic>
#include <thread>
#include <functional>

namespace bridge {

// Status information reported to the UI
struct BridgeStatus {
    bool     running        = false;
    bool     helper_alive   = false;
    bool     ipc_connected  = false;
    bool     video_active   = false;
    bool     audio_active   = false;
    uint32_t width          = 0;
    uint32_t height         = 0;
    uint32_t fps            = 0;
    uint32_t frames_sent    = 0;
    uint32_t frames_dropped = 0;
    std::string error_message;
};

// Callback to receive status updates (called on the controller thread)
using StatusCallback = std::function<void(const BridgeStatus&)>;

class BridgeController {
public:
    BridgeController();
    ~BridgeController();

    // Non-copyable
    BridgeController(const BridgeController&) = delete;
    BridgeController& operator=(const BridgeController&) = delete;

    // Callback for startAsync(). ok=false with an empty error means the
    // start was cancelled by stop(). Called on the start worker thread.
    using StartCallback = std::function<void(bool ok, const std::string& error)>;

    // Start the bridge on a worker thread so OBS's UI never blocks while the
    // helper launches and handshakes. Returns false if already starting or
    // running (the callback is then not called).
    bool startAsync(const BridgeSettings& settings, StartCallback done);

    // Stop the bridge cleanly. Also cancels a start in progress.
    void stop();

    // Is the bridge currently running?
    bool isRunning() const { return running_.load(); }

    // Is a startAsync() still in progress?
    bool isStarting() const { return starting_.load(); }

    // Get current status snapshot.
    BridgeStatus getStatus() const;

    // Set a callback for status updates (thread-safe, called periodically).
    void setStatusCallback(StatusCallback callback);

private:
    // Synchronous start (runs on the start worker thread).
    bool start(const BridgeSettings& settings);

    // Undo a partially completed start and record the error.
    void failStart(const char* message, bool helper_launched);

    // Connect to the helper's pipe, retrying until it is up or we give up.
    bool connectToHelper();

    // Launch the helper exe as a child process.
    bool launchHelper();

    // Terminate the helper process.
    void terminateHelper();

    // Check if the helper process is still alive.
    bool isHelperAlive() const;

    // Perform the IPC handshake (HELLO / HELLO_ACK).
    bool performHandshake();

    // Send CONFIGURE message to helper.
    bool sendConfiguration();

    // Background thread for heartbeat and status polling.
    void heartbeatLoop();

    // ---- Components ----
    IPCClient        ipc_;
    OBSVideoCapture  video_capture_;
    OBSAudioMixer    audio_mixer_;
    BridgeSettings   settings_;

    // ---- Helper process ----
    HANDLE           helper_process_ = nullptr;
    HANDLE           helper_thread_  = nullptr;

    // ---- State ----
    std::atomic<bool> running_{false};
    std::atomic<bool> starting_{false};
    std::atomic<bool> cancel_start_{false};
    std::thread       start_thread_;
    BridgeStatus      status_;
    mutable std::mutex status_mutex_;

    // ---- Heartbeat thread ----
    std::thread      heartbeat_thread_;
    std::atomic<bool> heartbeat_stop_{false};

    // ---- Status callback ----
    StatusCallback   status_callback_;
    std::mutex       callback_mutex_;

    // Find the helper executable path (next to our plugin DLL)
    std::wstring findHelperPath();
};

} // namespace bridge
