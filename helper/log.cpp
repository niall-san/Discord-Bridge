// ============================================================================
// log.cpp — Helper process logging implementation
// ============================================================================

#include "log.h"
#include "bridge_config.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdio>
#include <cstdarg>
#include <ctime>
#include <string>
#include <share.h>

namespace helper {

static FILE* g_log_file = nullptr;

void logInit()
{
    // Log next to the plugin's settings:
    //   %APPDATA%\obs-studio\plugin_config\discord-bridge\obs-discord-share.log
    // (the working directory is OBS's install folder, which isn't writable).
    // The previous session's log is kept as obs-discord-share.prev.log.
    wchar_t appdata[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
    if (n == 0 || n >= MAX_PATH)
        return;

    std::wstring dir = std::wstring(appdata) + L"\\obs-studio\\plugin_config\\discord-bridge";
    CreateDirectoryW((std::wstring(appdata) + L"\\obs-studio").c_str(), nullptr);
    CreateDirectoryW((std::wstring(appdata) + L"\\obs-studio\\plugin_config").c_str(), nullptr);
    CreateDirectoryW(dir.c_str(), nullptr);

    std::wstring path = dir + L"\\obs-discord-share.log";
    std::wstring prev = dir + L"\\obs-discord-share.prev.log";
    MoveFileExW(path.c_str(), prev.c_str(), MOVEFILE_REPLACE_EXISTING);

    g_log_file = _wfsopen(path.c_str(), L"w", _SH_DENYWR);
    if (g_log_file) {
        fprintf(g_log_file, "=== Session started ===\n");
        fflush(g_log_file);
    }
}

void logShutdown()
{
    if (g_log_file) {
        fprintf(g_log_file, "=== Session ended ===\n");
        fclose(g_log_file);
        g_log_file = nullptr;
    }
}

static const char* levelStr(int level)
{
    switch (level) {
    case 0: return "DEBUG";
    case 1: return "INFO";
    case 2: return "WARN";
    case 3: return "ERROR";
    default: return "???";
    }
}

void logMessage(int level, const char* format, ...)
{
    char msg[1024];
    va_list args;
    va_start(args, format);
    vsnprintf(msg, sizeof(msg), format, args);
    va_end(args);

    // Format: [DiscordShare] [LEVEL] message
    char line[1200];
    snprintf(line, sizeof(line), "%s[%s] %s\n",
             bridge::LOG_PREFIX_HELPER, levelStr(level), msg);

    // Output to debugger
    OutputDebugStringA(line);

    // Output to log file
    if (g_log_file) {
        // Add timestamp
        time_t now = time(nullptr);
        struct tm t;
        localtime_s(&t, &now);
        fprintf(g_log_file, "%04d-%02d-%02d %02d:%02d:%02d %s",
                t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
                t.tm_hour, t.tm_min, t.tm_sec, line);
        fflush(g_log_file);
    }
}

} // namespace helper
