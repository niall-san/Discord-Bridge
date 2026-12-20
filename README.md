# Discord Bridge — OBS Plugin

Send your OBS video and audio output to Discord screen sharing without extra preview windows or projectors.

Discord Bridge is a Windows-only OBS plugin that captures your OBS program output and renders it into a lightweight helper window. You then screen-share that window in Discord via **Go Live** or **Screen Share** — Discord picks up both the video and audio automatically.

## How It Works

1. **OBS Plugin** (`discord-bridge.dll`) — Loads inside OBS as a dock panel. After OBS composites each frame, it draws the program output (scaled on the GPU) into a ring of shared Direct3D 11 textures, and writes audio from the main mix to shared memory.
2. **Helper Process** (`obs-discord-share.exe`) — A small Win32 window that opens those shared textures on the same GPU, copies the newest one and presents it via DirectX 11, and plays audio via WASAPI. This is the window you share in Discord.
3. **IPC** — Video frames never leave the GPU: only texture handles and frame counters go through shared memory (keyed mutexes guard each texture). Audio uses a shared-memory ring buffer; a named pipe carries control messages.

OBS must use its Direct3D 11 renderer (the Windows default). The plugin and helper must come from the same build.

## Features

- Captures OBS program output at a configurable resolution (720p → 1440p)
- Resolution presets optimized for Discord (including 1440p for Nitro)
- Configurable frame rate (30 or 60 fps)
- Audio capture from the main OBS mix
- Dock panel UI with start/stop, status indicators, and frame counters
- DirectX 11 rendering in the helper window
- WASAPI audio playback (Discord captures per-app audio when screen sharing)

## Prerequisites

- **Windows 10/11** (x64)
- **OBS Studio 32.x** installed
- **Visual Studio 2022 or later** with the C++ desktop workload
- **Internet connection** on first build (downloads OBS headers and Qt6 via vcpkg)

## Building

```powershell
# Make sure cmake is on your PATH (VS ships one in CommonExtensions\Microsoft\CMake\CMake\bin)
cmake -B build -A x64
cmake --build build --config RelWithDebInfo
```

CMake will automatically:
- Detect your OBS installation (or pass `-DOBS_DIR="C:/path/to/obs-studio"`)
- Detect the VS-bundled vcpkg and install Qt6
- Download OBS 32.0.4 source headers
- Generate import libraries from your installed OBS DLLs

## Installing

Copy the two built files into your OBS plugins directory:

```powershell
copy build\plugin\RelWithDebInfo\discord-bridge.dll  "C:\Program Files\obs-studio\obs-plugins\64bit\"
copy build\helper\RelWithDebInfo\obs-discord-share.exe "C:\Program Files\obs-studio\obs-plugins\64bit\"
```

Restart OBS. The **Discord Bridge** dock should appear (View → Docks → Discord Bridge).

## Usage

1. Open OBS and find the **Discord Bridge** dock panel.
2. Choose your resolution preset and frame rate.
3. **Set the Audio Output Device** — To avoid hearing double audio (once from your speakers and once from Discord), select an unused audio output device from the **Audio Output Device** dropdown. A virtual device like **"Steam Streaming Speakers"** works well for this — the helper will play audio to that device instead of your default speakers, and Discord will still capture it via per-app audio. If you leave it set to "Default", audio goes to your normal speakers.
4. Click **Start** — the helper window ("OBS Discord Share") will open.
5. In Discord, start a **Screen Share** or **Go Live** and select the "OBS Discord Share" window.
6. Your OBS output is now streaming to Discord.
7. Click **Stop** in the dock to end.

> **Tip:** Steam Streaming Speakers is available if you have Steam installed. Any virtual audio output device will work — the key is to pick one that isn't routed to your actual speakers so you don't hear the audio twice.

## Project Structure

```
├── CMakeLists.txt          Root build file
├── vcpkg.json              vcpkg manifest (Qt6)
├── cmake/
│   ├── SetupOBS.cmake      Downloads OBS headers, generates import libs
│   ├── generate_implib.cmake  Helper script for .lib generation
│   └── ObsPluginHelpers.cmake Install helpers
├── shared/                 Headers shared between plugin and helper
│   ├── bridge_config.h     Constants (names, defaults, limits)
│   ├── bridge_protocol.h   IPC message types and structs
│   └── bridge_types.h      Shared memory layout (video/audio headers)
├── plugin/                 OBS plugin (discord-bridge.dll)
│   ├── plugin-main.cpp     OBS module entry points
│   ├── bridge-dock.*       Qt6 dock widget UI
│   ├── bridge-controller.* Orchestrates capture → IPC → helper lifecycle
│   ├── obs-video-capture.* Raw video callback from OBS
│   ├── obs-audio-mixer.*   Raw audio callback from OBS
│   ├── ipc-client.*        Shared memory + pipe writer
│   ├── settings.*          Persistent settings (JSON)
│   └── log.*               OBS blog() wrapper
└── helper/                 Helper process (obs-discord-share.exe)
    ├── main.cpp            WinMain entry point
    ├── app.*               Application orchestrator
    ├── window.*            Win32 window creation
    ├── renderer.*          DirectX 11 rendering
    ├── audio-player.*      WASAPI audio playback
    ├── ipc-server.*        Shared memory + pipe reader
    └── log.*               Debug logging
```

## License

This project is provided as-is for personal use.
