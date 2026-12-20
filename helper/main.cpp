// ============================================================================
// main.cpp — Helper process entry point (WinMain)
// ============================================================================
// Launches the "OBS Discord Share" helper window process.
// This process is started by the OBS plugin and creates a window that the
// user selects in Discord's screen share / Go Live picker.
//
// Lifecycle:
//   1. WinMain initializes COM (for WASAPI)
//   2. Creates App instance
//   3. App initializes window, renderer, audio, IPC
//   4. App runs the message loop
//   5. On exit (WM_QUIT or SHUTDOWN message), App cleans up
// ============================================================================

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>  // CoInitializeEx

#include "app.h"
#include "log.h"

int WINAPI WinMain(HINSTANCE /*hInstance*/, HINSTANCE /*hPrevInstance*/,
                   LPSTR /*lpCmdLine*/, int /*nCmdShow*/)
{
    // Initialize COM for WASAPI audio
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr)) {
        OutputDebugStringA("[DiscordShare] CoInitializeEx failed!\n");
        return 1;
    }

    // Stay responsive while a game saturates the CPU
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);

    // Initialize logging
    helper::logInit();
    HLOG_INFO("OBS Discord Share helper starting (PID %lu)", GetCurrentProcessId());

    int exit_code = 0;
    {
        helper::App app;

        if (!app.init()) {
            HLOG_ERROR("Failed to initialize — exiting");
            exit_code = 1;
        } else {
            exit_code = app.run();
        }
    }

    HLOG_INFO("Helper exiting with code %d", exit_code);
    helper::logShutdown();

    CoUninitialize();
    return exit_code;
}
