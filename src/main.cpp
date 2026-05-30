#include <windows.h>
#include <gdiplus.h>
#include <string>
#include "timer.h"
#include "lockscreen.h"
#include "password.h"
#include "config.h"
#include "registry.h"

static TimerEngine g_timer;
static HWND g_hBgWnd = nullptr;
static UINT_PTR g_timerId = 0;

static AppConfig g_config;

// Auto-recover daily state
static int g_todayRecoversUsed = 0;
static int g_lastCheckDay   = -1;
static int g_lastCheckMonth = -1;

static int GetTodayAutoRecoverMax(const AppConfig& cfg) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    return cfg.autoRecoverMax[st.wDayOfWeek];
}

static void ResetRecoverCountIfNewDay() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    if (st.wDay != g_lastCheckDay || st.wMonth != g_lastCheckMonth) {
        g_todayRecoversUsed = 0;
        g_lastCheckDay   = st.wDay;
        g_lastCheckMonth = st.wMonth;
    }
}

static void SaveCurrentState(bool locked, ULONGLONG totalRunSeconds) {
    RuntimeState st;
    st.totalRunSeconds = totalRunSeconds;
    st.wasLocked       = locked;
    st.lockStartedUtc  = locked ? GetUtcFileTime() : 0;
    st.autoRecoverUsed = g_todayRecoversUsed;
    SYSTEMTIME lt;
    GetLocalTime(&lt);
    st.stateYear  = lt.wYear;
    st.stateMonth = lt.wMonth;
    st.stateDay   = lt.wDay;
    SaveRuntimeState(st);
}

static LRESULT CALLBACK BgWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_TIMER:
        if (wParam == 1) {
            if (!g_timer.IsLocked()) {
                // Save running time every second
                SaveCurrentState(false, g_timer.ElapsedMs() / 1000);

                if (g_timer.HasTimedOut()) {
                    g_timer.SetLocked(true);

                    ResetRecoverCountIfNewDay();
                    int maxRecovers = GetTodayAutoRecoverMax(g_config);

                    // Save: entering lock
                    SaveCurrentState(true, g_timer.ElapsedMs() / 1000);

                    EnterLockScreen(GetModuleHandle(nullptr), g_config.lockMessage,
                                    maxRecovers, g_config.autoRecoverDelayMs,
                                    &g_todayRecoversUsed);

                    g_timer.Reset();
                    g_timer.SetLocked(false);

                    // Save: exited lock, now unlocked with fresh timer
                    SaveCurrentState(false, 0);
                }
            }
        }
        break;
    case WM_QUERYENDSESSION:
        // Save state before system shutdown
        if (!g_timer.IsLocked()) {
            SaveCurrentState(false, g_timer.ElapsedMs() / 1000);
        }
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        break;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR lpCmdLine, int) {
    // Parse command line
    std::string cmdLine(lpCmdLine ? lpCmdLine : "");
    // --set-password <new_password>
    if (cmdLine.find("--set-password") != std::string::npos) {
        size_t pos = cmdLine.find("--set-password");
        pos += 14;
        std::string rest = cmdLine.substr(pos);
        size_t start = rest.find_first_not_of(" \"");
        size_t end   = rest.find_last_not_of(" \"");
        if (start != std::string::npos && end != std::string::npos && start <= end) {
            std::string plain = rest.substr(start, end - start + 1);
            int wideLen = MultiByteToWideChar(CP_UTF8, 0, plain.c_str(), -1, nullptr, 0);
            std::wstring wPlain(wideLen, L'\0');
            MultiByteToWideChar(CP_UTF8, 0, plain.c_str(), -1, &wPlain[0], wideLen);
            if (!wPlain.empty() && wPlain.back() == L'\0') wPlain.pop_back();
            SetPassword(wPlain);
        }
        return 0;
    }

    // --install : copy to AppData and register auto-start
    if (cmdLine.find("--install") != std::string::npos) {
        InstallAutoStart();
        return 0;
    }

    // --uninstall : remove auto-start registry entry
    if (cmdLine.find("--uninstall") != std::string::npos) {
        UninstallAutoStart();
        return 0;
    }

    // Load configuration
    LoadConfig(g_config);

    // Initialize GDI+
    Gdiplus::GdiplusStartupInput gdiplusStartupInput;
    ULONG_PTR gdiplusToken = 0;
    Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, nullptr);

    // Set background image from config
    SetLockBackground(g_config.bgImagePath);

    // Initialize password manager with password hash from config
    SetPasswordHash(g_config.passwordHash);

    // ── Startup recovery: determine initial state ──
    ULONGLONG alreadyElapsedMs = 0;
    bool needImmediateLock = false;
    ULONGLONG lockElapsedMs = 0;

    RuntimeState st = {};
    if (LoadRuntimeState(st)) {
        SYSTEMTIME lt;
        GetLocalTime(&lt);
        bool crossDay = (st.stateYear != lt.wYear ||
                         st.stateMonth != lt.wMonth ||
                         st.stateDay != lt.wDay);

        if (!crossDay) {
            g_todayRecoversUsed = st.autoRecoverUsed;
            g_lastCheckDay   = st.stateDay;
            g_lastCheckMonth = st.stateMonth;

            if (st.wasLocked) {
                // Compute lock elapsed time including shutdown period
                ULONGLONG nowUtc = GetUtcFileTime();
                ULONGLONG elapsed100ns = nowUtc - st.lockStartedUtc;
                lockElapsedMs = elapsed100ns / 10000;  // 100ns → ms
                alreadyElapsedMs = st.totalRunSeconds * 1000;

                int maxRecovers = GetTodayAutoRecoverMax(g_config);
                if (maxRecovers > 0 &&
                    g_todayRecoversUsed < maxRecovers &&
                    lockElapsedMs >= g_config.autoRecoverDelayMs) {
                    // Auto-recover triggered during shutdown
                    g_todayRecoversUsed++;
                    alreadyElapsedMs = 0;  // timer resets after auto-recover
                } else {
                    // Still locked: enter lock screen immediately
                    needImmediateLock = true;
                }
            } else {
                // Was unlocked: continue from saved run time
                alreadyElapsedMs = st.totalRunSeconds * 1000;
                if (alreadyElapsedMs >= g_config.timeoutMs) {
                    // Timer expired while shut down — lock immediately
                    int maxRecovers = GetTodayAutoRecoverMax(g_config);
                    g_timer.Init(g_config.timeoutMs, alreadyElapsedMs);
                    g_timer.SetLocked(true);
                    SaveCurrentState(true, alreadyElapsedMs / 1000);
                    EnterLockScreen(GetModuleHandle(nullptr), g_config.lockMessage,
                                    maxRecovers, g_config.autoRecoverDelayMs,
                                    &g_todayRecoversUsed);
                    g_timer.Reset();
                    g_timer.SetLocked(false);
                    alreadyElapsedMs = 0;
                    SaveCurrentState(false, 0);
                }
            }
        }
    }

    // Initialize timer with persisted elapsed time
    g_timer.Init(g_config.timeoutMs, alreadyElapsedMs);
    if (!needImmediateLock) {
        SaveCurrentState(false, alreadyElapsedMs / 1000);
    }

    // Register a hidden message-only window class for the background timer
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.lpfnWndProc = BgWndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = L"ScreenTimerBackground";
    RegisterClassExW(&wc);

    g_hBgWnd = CreateWindowExW(
        0, wc.lpszClassName, L"ScreenTimerBg",
        WS_OVERLAPPED, 0, 0, 0, 0,
        HWND_MESSAGE, nullptr, hInstance, nullptr
    );

    g_timerId = SetTimer(g_hBgWnd, 1, 1000, nullptr);

    // Enter lock screen immediately if recovering from locked state
    if (needImmediateLock) {
        int maxRecovers = GetTodayAutoRecoverMax(g_config);
        g_timer.SetLocked(true);
        SaveCurrentState(true, alreadyElapsedMs / 1000);
        EnterLockScreen(GetModuleHandle(nullptr), g_config.lockMessage,
                        maxRecovers, g_config.autoRecoverDelayMs,
                        &g_todayRecoversUsed, lockElapsedMs);
        g_timer.Reset();
        g_timer.SetLocked(false);
        SaveCurrentState(false, 0);
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_timerId) KillTimer(g_hBgWnd, g_timerId);
    if (g_hBgWnd) DestroyWindow(g_hBgWnd);

    Gdiplus::GdiplusShutdown(gdiplusToken);
    return 0;
}
