#include "lockscreen.h"
#include "password.h"
#include "hook.h"
#include <windows.h>
#include <gdiplus.h>
#include <string>
#include <vector>

// ── Per-monitor window tracking ──
struct MonitorInfo {
    HMONITOR hMonitor;
    RECT     rcMonitor;
    HWND     hWnd;
    bool     isPrimary;
};

static std::vector<MonitorInfo> g_monitors;
static HWND g_hPrimaryWnd = nullptr;
static Gdiplus::Image* g_pBgImage = nullptr;
static std::wstring g_bgImagePath;
static HWND g_hEdit          = nullptr;
static HWND g_hError         = nullptr;
static WNDPROC g_oldEditProc = nullptr;

// Auto-recover state
static ULONGLONG g_lockStartTick    = 0;
static ULONGLONG g_recoverDelayMs   = 0;
static int       g_maxRecoversToday = 0;
static int*      g_pRecoversUsed    = nullptr;
static HWND      g_hCountdownLabel  = nullptr;
static HFONT     g_hCountdownFont   = nullptr;
static bool      g_autoRecoverReady = false;
static HWND      g_hUnlockBtn       = nullptr;

// Forward declarations
static LRESULT CALLBACK LockScreenWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
static LRESULT CALLBACK EditSubclassProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
static void OnUnlockAttempt(HWND hWnd);
static void CreatePasswordControls(HWND hParent, HINSTANCE hInstance, const std::wstring& message);
static HFONT CreateUIFont();
static void StealFocus(HWND hWnd);
static void PaintLockBackground(HWND hWnd, HDC hdc);

// ──────────────────────────────────────────────
// Monitor enumeration callback
// ──────────────────────────────────────────────
struct EnumCtx { HINSTANCE hInst; std::wstring* msg; int index; };
static BOOL CALLBACK MonitorEnumProc(HMONITOR hMon, HDC, LPRECT rc, LPARAM lp) {
    EnumCtx* ctx = reinterpret_cast<EnumCtx*>(lp);

    MonitorInfo mi;
    mi.hMonitor  = hMon;
    mi.rcMonitor = *rc;
    mi.isPrimary = (ctx->index == 0); // first monitor = primary
    ctx->index++;

    // Create fullscreen window for this monitor
    mi.hWnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        L"ScreenTimerLockScreen",
        L"",
        WS_POPUP,
        mi.rcMonitor.left, mi.rcMonitor.top,
        mi.rcMonitor.right - mi.rcMonitor.left,
        mi.rcMonitor.bottom - mi.rcMonitor.top,
        nullptr, nullptr, ctx->hInst, nullptr
    );

    g_monitors.push_back(mi);
    return TRUE;
}

// ──────────────────────────────────────────────
// Enter / Exit lock screen
// ──────────────────────────────────────────────
void SetLockBackground(const std::wstring& path) {
    g_bgImagePath = path;
}

void EnterLockScreen(HINSTANCE hInstance, const std::wstring& message,
                     int maxRecoversToday, ULONGLONG recoverDelayMs,
                     int* recoversUsedToday, ULONGLONG lockElapsedMs) {
    // Store auto-recover parameters
    g_maxRecoversToday = maxRecoversToday;
    g_recoverDelayMs   = recoverDelayMs;
    g_pRecoversUsed    = recoversUsedToday;
    g_lockStartTick    = GetTickCount64() - lockElapsedMs;
    g_hCountdownLabel  = nullptr;
    g_hCountdownFont   = nullptr;

    // Load background image (if path is set and not empty)
    if (!g_bgImagePath.empty()) {
        g_pBgImage = new Gdiplus::Image(g_bgImagePath.c_str());
        if (g_pBgImage->GetLastStatus() != Gdiplus::Ok) {
            delete g_pBgImage;
            g_pBgImage = nullptr;
        }
    }
    g_monitors.clear();

    // Register window class once
    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(WNDCLASSEXW);
    wc.lpfnWndProc   = LockScreenWndProc;
    wc.hInstance     = hInstance;
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"ScreenTimerLockScreen";
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    RegisterClassExW(&wc);

    // Enumerate monitors and create one fullscreen window per monitor
    EnumCtx ctx = { hInstance, const_cast<std::wstring*>(&message), 0 };
    EnumDisplayMonitors(nullptr, nullptr, MonitorEnumProc, reinterpret_cast<LPARAM>(&ctx));

    // Place password controls on the primary monitor's window first,
    // then show all windows — so WM_ACTIVATE can see g_hPrimaryWnd + g_hEdit.
    for (auto& mi : g_monitors) {
        if (mi.isPrimary) {
            g_hPrimaryWnd = mi.hWnd;
            CreatePasswordControls(mi.hWnd, hInstance, message);
        }
    }

    for (auto& mi : g_monitors) {
        ShowWindow(mi.hWnd, SW_SHOWMAXIMIZED);
        UpdateWindow(mi.hWnd);
    }

    // Steal foreground focus and push it into the password edit
    if (g_hPrimaryWnd) {
        StealFocus(g_hPrimaryWnd);
        SetFocus(g_hEdit);
    }

    // Confine cursor to the primary monitor
    for (auto& mi : g_monitors) {
        if (mi.isPrimary) {
            ClipCursor(&mi.rcMonitor);
            break;
        }
    }

    // Install hooks
    SetPasswordEditWnd(g_hEdit);
    InstallKeyboardHook();
    InstallMouseHook();

    // Start auto-recover timer if enabled and not all used up
    if (g_maxRecoversToday > 0 && *g_pRecoversUsed < g_maxRecoversToday && g_hPrimaryWnd) {
        SetTimer(g_hPrimaryWnd, TIMER_AUTO_RECOVER, 1000, nullptr);
    }

    // Nested message loop — blocks until password is correct
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
        if (msg.message == WM_UNLOCK) {
            break;
        }
    }

    ExitLockScreen();
}

void ExitLockScreen() {
    ClipCursor(nullptr);
    if (g_pBgImage) {
        delete g_pBgImage;
        g_pBgImage = nullptr;
    }
    UninstallMouseHook();
    UninstallKeyboardHook();
    SetPasswordEditWnd(nullptr);

    if (g_hCountdownFont) {
        DeleteObject(g_hCountdownFont);
        g_hCountdownFont = nullptr;
    }

    if (g_hEdit && g_oldEditProc) {
        SetWindowLongPtrW(g_hEdit, GWLP_WNDPROC,
            reinterpret_cast<LONG_PTR>(g_oldEditProc));
        g_oldEditProc = nullptr;
    }

    // Destroy all monitor windows
    for (auto& mi : g_monitors) {
        if (mi.hWnd) {
            DestroyWindow(mi.hWnd);
        }
    }
    g_monitors.clear();
    g_hPrimaryWnd      = nullptr;
    g_hEdit             = nullptr;
    g_hError            = nullptr;
    g_hCountdownLabel   = nullptr;
    g_maxRecoversToday  = 0;
    g_pRecoversUsed     = nullptr;
    g_autoRecoverReady  = false;
    g_hUnlockBtn        = nullptr;
}

// ──────────────────────────────────────────────
// Steal focus from foreground app
// ──────────────────────────────────────────────
static void StealFocus(HWND hWnd) {
    HWND hForeground = GetForegroundWindow();
    DWORD currentThreadId = GetCurrentThreadId();
    DWORD foregroundThreadId = 0;

    if (hForeground) {
        foregroundThreadId = GetWindowThreadProcessId(hForeground, nullptr);
    }

    bool attached = false;
    if (foregroundThreadId && foregroundThreadId != currentThreadId) {
        attached = AttachThreadInput(currentThreadId, foregroundThreadId, TRUE);
    }

    BringWindowToTop(hWnd);
    SetForegroundWindow(hWnd);
    SetActiveWindow(hWnd);

    if (attached) {
        AttachThreadInput(currentThreadId, foregroundThreadId, FALSE);
    }
}

// ──────────────────────────────────────────────
// UI control creation (only on primary monitor)
// ──────────────────────────────────────────────
static void CreatePasswordControls(HWND hParent, HINSTANCE hInstance, const std::wstring& message) {
    RECT rc;
    GetClientRect(hParent, &rc);
    int cx = rc.right - rc.left;
    int cy = rc.bottom - rc.top;

    HFONT hFont = CreateUIFont();

    int msgY = cy / 2 - 100;
    HWND hMsg = CreateWindowExW(0, L"STATIC", message.c_str(),
        WS_CHILD | WS_VISIBLE | SS_CENTER,
        cx / 2 - 250, msgY, 500, 40,
        hParent, reinterpret_cast<HMENU>(IDC_MSG_TEXT), hInstance, nullptr);
    SendMessageW(hMsg, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), TRUE);

    int editY = cy / 2 - 30;
    g_hEdit = CreateWindowExW(0, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_BORDER | ES_PASSWORD | ES_CENTER,
        cx / 2 - 150, editY, 300, 32,
        hParent, reinterpret_cast<HMENU>(IDC_PASSWORD_EDIT), hInstance, nullptr);
    SendMessageW(g_hEdit, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), TRUE);

    g_oldEditProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(g_hEdit, GWLP_WNDPROC,
            reinterpret_cast<LONG_PTR>(EditSubclassProc)));

    int btnY = cy / 2 + 20;
    g_hUnlockBtn = CreateWindowExW(0, L"BUTTON", L"解锁",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        cx / 2 - 60, btnY, 120, 36,
        hParent, reinterpret_cast<HMENU>(IDC_UNLOCK_BTN), hInstance, nullptr);
    SendMessageW(g_hUnlockBtn, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), TRUE);

    int errY = btnY + 50;
    g_hError = CreateWindowExW(0, L"STATIC", L"密码错误，请重试",
        WS_CHILD | SS_CENTER,
        cx / 2 - 200, errY, 400, 24,
        hParent, reinterpret_cast<HMENU>(IDC_ERROR_TEXT), hInstance, nullptr);
    SendMessageW(g_hError, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), TRUE);

    // Countdown label — only if auto-recover is available and NOT the last chance
    if (g_maxRecoversToday > 0 && *g_pRecoversUsed < g_maxRecoversToday) {
        g_hCountdownFont = CreateFontW(
            28, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
            L"Microsoft YaHei UI"
        );
        // Format initial countdown text
        ULONGLONG remaining = g_recoverDelayMs / 1000;
        WCHAR initText[64];
        swprintf(initText, 64, L"锁定剩余时间: %02llu:%02llu",
                 remaining / 60, remaining % 60);
        int cdy = btnY + 130;
        g_hCountdownLabel = CreateWindowExW(0, L"STATIC", initText,
            WS_CHILD | WS_VISIBLE | SS_CENTER,
            cx / 2 - 250, cdy, 500, 36,
            hParent, reinterpret_cast<HMENU>(IDC_COUNTDOWN_TEXT), hInstance, nullptr);
        SendMessageW(g_hCountdownLabel, WM_SETFONT,
                     reinterpret_cast<WPARAM>(g_hCountdownFont), TRUE);
    }
}

static HFONT CreateUIFont() {
    return CreateFontW(
        22, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        L"Microsoft YaHei UI"
    );
}

static void SetControlColors(HDC hdc) {
    SetTextColor(hdc, RGB(255, 255, 255));
    SetBkColor(hdc, RGB(0, 0, 0));
}

static void OnUnlockAttempt(HWND hWnd) {
    // Auto-recover is ready — unlock without password, consuming one chance
    if (g_autoRecoverReady) {
        if (g_pRecoversUsed) *g_pRecoversUsed += 1;
        PostMessageW(hWnd, WM_UNLOCK, 0, 0);
        return;
    }

    WCHAR buf[256] = {};
    GetWindowTextW(g_hEdit, buf, 256);

    if (ValidatePassword(buf)) {
        PostMessageW(hWnd, WM_UNLOCK, 0, 0);
    } else {
        SetWindowTextW(g_hEdit, L"");
        ShowWindow(g_hError, SW_SHOW);
        SetTimer(hWnd, TIMER_HIDE_ERROR, 3000, nullptr);
        SetFocus(g_hEdit);
    }
}

static void PaintLockBackground(HWND hWnd, HDC hdc) {
    RECT rc;
    GetClientRect(hWnd, &rc);
    int cw = rc.right - rc.left;
    int ch = rc.bottom - rc.top;
    if (cw <= 0 || ch <= 0) return;

    HDC memDc = CreateCompatibleDC(hdc);
    if (!memDc) return;

    HBITMAP memBmp = CreateCompatibleBitmap(hdc, cw, ch);
    if (!memBmp) {
        DeleteDC(memDc);
        return;
    }

    HGDIOBJ oldBmp = SelectObject(memDc, memBmp);
    HBRUSH hBlack = reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    FillRect(memDc, &rc, hBlack);

    if (g_pBgImage) {
        Gdiplus::Graphics g(memDc);
        Gdiplus::REAL iw = static_cast<Gdiplus::REAL>(g_pBgImage->GetWidth());
        Gdiplus::REAL ih = static_cast<Gdiplus::REAL>(g_pBgImage->GetHeight());
        if (iw > 0 && ih > 0) {
            g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            Gdiplus::REAL scale = std::min(static_cast<Gdiplus::REAL>(cw) / iw,
                                           static_cast<Gdiplus::REAL>(ch) / ih);
            Gdiplus::REAL dw = iw * scale;
            Gdiplus::REAL dh = ih * scale;
            Gdiplus::REAL dx = (static_cast<Gdiplus::REAL>(cw) - dw) / 2.0f;
            Gdiplus::REAL dy = (static_cast<Gdiplus::REAL>(ch) - dh) / 2.0f;
            g.DrawImage(g_pBgImage, Gdiplus::RectF(dx, dy, dw, dh),
                        0.0f, 0.0f, iw, ih, Gdiplus::UnitPixel);
        }
    }

    BitBlt(hdc, 0, 0, cw, ch, memDc, 0, 0, SRCCOPY);
    SelectObject(memDc, oldBmp);
    DeleteObject(memBmp);
    DeleteDC(memDc);
}

// ──────────────────────────────────────────────
// Edit subclass — intercept Enter / Tab
// ──────────────────────────────────────────────
static LRESULT CALLBACK EditSubclassProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_KEYDOWN:
        if (wParam == VK_RETURN) {
            OnUnlockAttempt(GetParent(hWnd));
            return 0;
        }
        if (wParam == VK_TAB) {
            return 0;
        }
        break;
    }
    return CallWindowProcW(g_oldEditProc, hWnd, msg, wParam, lParam);
}

// ──────────────────────────────────────────────
// Lock screen window procedure (all monitors)
// ──────────────────────────────────────────────
static LRESULT CALLBACK LockScreenWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    bool isPrimary = (hWnd == g_hPrimaryWnd);

    switch (msg) {
    case WM_CREATE:
        // Every lock screen window runs a keepalive timer to hold TOPMOST
        SetTimer(hWnd, TIMER_KEEPALIVE, 200, nullptr);
        break;

    case WM_ERASEBKGND:
        // Skip default erase — we paint everything in WM_PAINT to avoid flicker
        return TRUE;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hWnd, &ps);
        PaintLockBackground(hWnd, hdc);
        EndPaint(hWnd, &ps);
        break;
    }

    case WM_CTLCOLORSTATIC: {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        HWND hCtrl = reinterpret_cast<HWND>(lParam);
        if (hCtrl == g_hCountdownLabel) {
            if (g_pBgImage) {
                SetBkMode(hdc, TRANSPARENT);
                SetTextColor(hdc, RGB(0, 0, 0));
                return reinterpret_cast<LRESULT>(GetStockObject(HOLLOW_BRUSH));
            }
            SetBkColor(hdc, RGB(0, 0, 0));
            SetTextColor(hdc, RGB(255, 255, 255));
            return reinterpret_cast<LRESULT>(GetStockObject(BLACK_BRUSH));
        }
        if (g_pBgImage) {
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, RGB(0, 0, 0));
            return reinterpret_cast<LRESULT>(GetStockObject(HOLLOW_BRUSH));
        }
        SetControlColors(hdc);
        return reinterpret_cast<LRESULT>(GetStockObject(BLACK_BRUSH));
    }
    case WM_CTLCOLOREDIT: {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        if (g_pBgImage) {
            // White input box with dark text
            SetBkColor(hdc, RGB(255, 255, 255));
            SetTextColor(hdc, RGB(0, 0, 0));
            return reinterpret_cast<LRESULT>(GetStockObject(WHITE_BRUSH));
        }
        SetTextColor(hdc, RGB(255, 255, 255));
        SetBkColor(hdc, RGB(30, 30, 30));
        return reinterpret_cast<LRESULT>(GetStockObject(BLACK_BRUSH));
    }
    case WM_CTLCOLORBTN: {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        SetTextColor(hdc, RGB(255, 255, 255));
        SetBkColor(hdc, RGB(60, 60, 60));
        return reinterpret_cast<LRESULT>(GetStockObject(BLACK_BRUSH));
    }

    case WM_ACTIVATE:
        if (isPrimary && LOWORD(wParam) != WA_INACTIVE && g_hEdit) {
            SetFocus(g_hEdit);
        }
        break;

    case WM_LBUTTONDOWN:
        if (isPrimary && g_hEdit && GetFocus() != g_hEdit) {
            SetFocus(g_hEdit);
        }
        break;

    case WM_COMMAND: {
        WORD id = LOWORD(wParam);
        WORD code = HIWORD(wParam);
        if (id == IDC_UNLOCK_BTN && code == BN_CLICKED) {
            OnUnlockAttempt(hWnd);
        }
        break;
    }

    case WM_KEYDOWN:
        if (wParam == VK_RETURN) {
            OnUnlockAttempt(hWnd);
            return 0;
        }
        break;

    case WM_TIMER:
        switch (wParam) {
        case TIMER_KEEPALIVE:
            // Re-assert TOPMOST every 200ms so no window can cover us
            SetWindowPos(hWnd, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE |
                         SWP_NOSENDCHANGING | SWP_NOREDRAW);
            break;
        case TIMER_HIDE_ERROR:
            if (g_hError) {
                ShowWindow(g_hError, SW_HIDE);
            }
            KillTimer(hWnd, TIMER_HIDE_ERROR);
            break;
        case TIMER_AUTO_RECOVER: {
            ULONGLONG elapsed = GetTickCount64() - g_lockStartTick;
            if (elapsed >= g_recoverDelayMs) {
                // Auto-recover ready — user must click to unlock
                g_autoRecoverReady = true;
                KillTimer(hWnd, TIMER_AUTO_RECOVER);
                if (g_hCountdownLabel) {
                    RECT rc;
                    GetWindowRect(g_hCountdownLabel, &rc);
                    HWND hParent = GetParent(g_hCountdownLabel);
                    ShowWindow(g_hCountdownLabel, SW_HIDE);
                    if (hParent) {
                        MapWindowPoints(HWND_DESKTOP, hParent, reinterpret_cast<POINT*>(&rc), 2);
                        InvalidateRect(hParent, &rc, TRUE);
                    }
                }
                if (g_hUnlockBtn) {
                    SetWindowTextW(g_hUnlockBtn, L"自动解锁");
                }
            } else if (g_hCountdownLabel) {
                ULONGLONG remaining = (g_recoverDelayMs - elapsed) / 1000;
                WCHAR buf[64];
                swprintf(buf, 64, L"锁定剩余时间: %02llu:%02llu",
                         remaining / 60, remaining % 60);
                SetWindowTextW(g_hCountdownLabel, buf);
                // Force repaint of both parent (for background) and label to avoid
                // overlapping text artifacts when using TRANSPARENT bkmode
                RECT rc;
                GetWindowRect(g_hCountdownLabel, &rc);
                HWND hParent = GetParent(g_hCountdownLabel);
                if (hParent) {
                    MapWindowPoints(HWND_DESKTOP, hParent, reinterpret_cast<POINT*>(&rc), 2);
                    InvalidateRect(hParent, &rc, TRUE);
                }
                InvalidateRect(g_hCountdownLabel, nullptr, TRUE);
            }
            break;
        }
        }
        break;

    case WM_DESTROY:
        KillTimer(hWnd, TIMER_KEEPALIVE);
        break;
    }

    return DefWindowProcW(hWnd, msg, wParam, lParam);
}
