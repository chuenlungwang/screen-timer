#pragma once
#include <windows.h>
#include <string>

struct AppConfig {
    ULONGLONG    timeoutMs;
    std::wstring passwordHash;
    std::wstring bgImagePath;
    std::wstring lockMessage;
    int          autoRecoverMax[7];    // 0=Sun..6=Sat, max auto-recovers per day, 0=disabled
    ULONGLONG    autoRecoverDelayMs;   // delay before auto-unlock (ms)
};

// Load config from %APPDATA%\ScreenTimer\config.ini.
// Returns true on success; on first run, creates the file with defaults.
bool LoadConfig(AppConfig& cfg);

// Write updated config (only fields that changed) back to disk.
bool SaveConfig(const AppConfig& cfg);

// Update password: hash the plain text and save to config.
bool SetPassword(const std::wstring& plainPassword);

// ── Runtime state (persisted across restarts) ──

struct RuntimeState {
    ULONGLONG totalRunSeconds;   // cumulative unlocked running time today
    bool      wasLocked;         // was in locked state when last saved
    ULONGLONG lockStartedUtc;    // UTC FILETIME when lock started (0 if not locked)
    int       autoRecoverUsed;   // auto-recovers used today
    int       stateYear;         // date this state applies to
    int       stateMonth;
    int       stateDay;
};

void SaveRuntimeState(const RuntimeState& st);
bool LoadRuntimeState(RuntimeState& st);
ULONGLONG GetUtcFileTime();
