# Discord Bridge — OBS Plugin

Send your OBS video and audio output to Discord screen sharing without extra preview windows or projectors.

Discord Bridge is a Windows-only OBS plugin that captures your OBS program output and renders it into a lightweight helper window. You then screen-share that window in Discord via **Go Live** or **Screen Share** — Discord picks up both the video and audio automatically.

> **Unofficial project.** Discord Bridge is not affiliated with, endorsed by, or sponsored by Discord Inc. or the OBS Project. "Discord" and "OBS Studio" are trademarks of their respective owners.

## Why?

Sharing an HDR game or an HDR desktop directly in Discord often looks washed out and far too bright to viewers, because Discord doesn't tone-map HDR content down to SDR properly. OBS does: with OBS set to an SDR colour space, its capture sources convert HDR to SDR, and you can tune the result with OBS's **SDR White Level** setting.

The usual workaround is to share an OBS preview or projector window in Discord instead, but that carries no sound: Discord captures audio from the window's app, and OBS doesn't play your stream's audio through its preview. Viewers get the picture but no game audio.

Discord Bridge solves both problems. It shows OBS's correctly converted output in its own window and plays OBS's audio mix from that same window, so a single window share in Discord carries the right picture and the right sound. You also get everything else OBS offers (scenes, overlays, filters, audio mixing) in your Discord stream.

To get the conversion, leave OBS on an SDR colour space (Settings → Advanced → Video → Color Space: **sRGB** or **Rec. 709**) and adjust **SDR White Level** if the picture is too bright or too dark.

## How It Works

1. **OBS Plugin** (`discord-bridge.dll`) — Loads inside OBS as a dock panel. After OBS composites each frame, it draws the program output (scaled on the GPU) into a ring of shared Direct3D 11 textures, and writes audio from the main mix to shared memory.
2. **Helper Process** (`obs-discord-share.exe`) — A small Win32 window that opens those shared textures on the same GPU, copies the newest one and presents it via DirectX 11, and plays audio via WASAPI. This is the window you share in Discord.
3. **IPC** — Video frames never leave the GPU: only texture handles and frame counters go through shared memory (keyed mutexes guard each texture). Audio uses a shared-memory ring buffer; a named pipe carries control messages.

OBS must use its Direct3D 11 renderer (the Windows default). The plugin and helper must come from the same build.

## Features

- Sends the OBS program output to Discord at 720p, 1080p or 1440p, at 30 or 60 fps
- Video stays on the GPU end to end, so it adds very little load while you game
- Audio from the main OBS mix, kept in sync with automatic clock-drift correction
- Dock panel in OBS with start/stop, status and frame counters
- Optional separate audio output device so you don't hear your stream twice

**Current limitations:** only the program output is captured (the Preview, Specific Scene and Specific Source modes fall back to it), and audio always comes from the main mix.

## Requirements

- **Windows 10/11** (x64)
- **OBS Studio 32 or 33**, using its **Direct3D 11** renderer (the Windows default: Settings → Advanced → Video → Renderer)
- **Discord desktop app** (screen sharing a window with audio doesn't work from the browser version)

## Installing

### From a release (recommended)

1. Close OBS.
2. Download `discord-bridge-windows-x64.zip` from the [latest release](../../releases/latest).
3. Extract it into `C:\ProgramData\obs-studio\plugins\`, so you end up with `C:\ProgramData\obs-studio\plugins\discord-bridge\bin\64bit\discord-bridge.dll` (and `obs-discord-share.exe` next to it). Create the `plugins` folder if it doesn't exist. `ProgramData` is hidden by default: paste the path into File Explorer's address bar.
4. Start OBS. The **Discord Bridge** dock should appear; if not, enable it under **Docks → Discord Bridge**.

When updating, replace the whole `discord-bridge` folder: the plugin and helper must come from the same version.

> **Upgrading from an older install?** Earlier versions were copied into `C:\Program Files\obs-studio\obs-plugins\64bit\`, which OBS's Plugin Manager now marks as **Legacy**. Delete `discord-bridge.dll` and `obs-discord-share.exe` from there (needs administrator rights) so only the new copy loads.

### Building from source

You'll need **Visual Studio 2022 or later** with the *Desktop development with C++* workload, and an internet connection on the first build (it downloads OBS headers and Qt6 via vcpkg).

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

Then copy the two built files into OBS's plugin folder and restart OBS:

```powershell
$dest = "C:\ProgramData\obs-studio\plugins\discord-bridge\bin\64bit"
New-Item -ItemType Directory -Force $dest | Out-Null
Copy-Item build\plugin\RelWithDebInfo\discord-bridge.dll, build\helper\RelWithDebInfo\obs-discord-share.exe $dest
```

## Using it with Discord

### 1. Set up the dock in OBS

1. Open the **Discord Bridge** dock.
2. Pick a **resolution preset**. Choose one your Discord plan can actually stream (see below); sending more than Discord will show just wastes GPU time.
3. Pick an **Audio Output Device** (recommended, see [Avoiding double audio](#avoiding-double-audio)).
4. Click **Start Bridge**. A window called **OBS Discord Share** opens, showing your OBS output.

### 2. Share the window in Discord

1. Join a voice channel (or start a call) in the Discord desktop app.
2. Click **Share Your Screen** (or **Go Live** in a server).
3. Switch to the **Applications** / **Windows** tab and choose **OBS Discord Share**. Don't pick a whole screen: window sharing is what lets Discord capture the helper's audio.
4. Set the stream quality to match the preset you chose in OBS, then click **Go Live**.

Your viewers now see and hear your OBS output. Click **Stop Bridge** in the dock when you're done; the helper window closes on its own.

### Stream quality and Nitro

Discord caps resolution and frame rate by plan. Without Nitro, streams are limited (typically 720p at 30 fps); higher settings such as 1080p60 and 1440p need Nitro. Check Discord's current limits and set the dock's preset to match.

### Avoiding double audio

The helper plays your OBS audio so Discord can capture it. If it plays to your normal speakers or headset, you hear everything twice. Instead, select an output device in the dock that isn't routed to your ears, such as **Steam Streaming Speakers** (installed with Steam) or any virtual audio cable. Discord still captures the audio, because it records per application rather than per device.

## Troubleshooting

| Problem | What to try |
|---|---|
| Viewers see a black screen | Don't minimise the **OBS Discord Share** window; Discord can't capture minimised windows. Put it behind other windows or on another monitor instead. |
| Start fails with "Failed to create shared video textures" | OBS must use the Direct3D 11 renderer (Settings → Advanced → Video). |
| Start fails with "IPC handshake failed" | The `.dll` and `.exe` are from different versions. Reinstall both from the same release. |
| No audio for viewers | Share the **window**, not the whole screen, and make sure audio sharing is enabled in Discord's share dialog. Check the dock's audio status shows **Active**. |
| OBS lags or skips frames while a demanding game runs | Run OBS as administrator, which lets it raise its GPU priority, and lower the dock's preset. The dock's **dropped** counter shows frames the bridge skipped because the helper was busy. |
| Shared HDR games still look too bright or dull | Make sure OBS's colour space is SDR (sRGB or Rec. 709) and adjust **SDR White Level** in Settings → Advanced → Video. |
| The dock isn't there | Check both files are in `C:\ProgramData\obs-studio\plugins\discord-bridge\bin\64bit\`, then look under **Docks** in the menu bar. OBS's log (Help → Log Files) shows lines starting with `[DiscordBridge]`. |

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
│   ├── obs-video-capture.* Renders program output into shared GPU textures
│   ├── obs-audio-mixer.*   Raw audio callback from OBS
│   ├── ipc-client.*        Shared memory + named pipe (plugin side)
│   ├── settings.*          Persistent settings (JSON)
│   └── log.*               OBS blog() wrapper
└── helper/                 Helper process (obs-discord-share.exe)
    ├── main.cpp            WinMain entry point
    ├── app.*               Application orchestrator
    ├── window.*            Win32 window creation
    ├── renderer.*          Opens the shared textures and presents them (D3D11)
    ├── audio-player.*      WASAPI playback with clock-drift correction
    ├── ipc-server.*        Shared memory + named pipe (helper side)
    └── log.*               Debug logging
```

## License

[MIT](LICENSE)

## AI disclosure

This project was written largely with AI coding assistants (OpenAI Codex and Anthropic Claude), with direction, review and testing by a human. It is a hobby project, provided as-is with no warranty: read the code before relying on it, and please open an issue if you find a bug.
