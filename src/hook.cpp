#include "hook.h"

static HHOOK g_hKeyboardHook = nullptr;
static HWND  g_hPasswordEdit = nullptr;

void SetPasswordEditWnd(HWND hEdit) { g_hPasswordEdit = hEdit; }
HWND GetPasswordEditWnd()         { return g_hPasswordEdit; }

static bool IsKeyDown(int vk) {
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

// ──────────────────────────────────────────────
// Full ShouldBlock rule table — 6 categories, 40+ rules
// Each rule: { vkCode, ctrl, alt, shift, win, matchAnyExtraMod }
// ──────────────────────────────────────────────

bool ShouldBlockKey(DWORD vk, bool ctrl, bool alt, bool shift, bool win) {
    // ═══════════════════════════════════════════
    // Category 1: Process termination / system control
    // ═══════════════════════════════════════════
    if (ctrl && shift && !alt && !win && vk == VK_ESCAPE) return true;  // Ctrl+Shift+Esc
    // Ctrl+Alt+Del is handled by SAS mitigation — this hook cannot intercept it
    if (win && !ctrl && !alt && !shift && vk == 'R') return true;       // Win+R
    if (win && !ctrl && !alt && !shift && vk == 'X') return true;       // Win+X
    if (win && !ctrl && !alt && !shift && vk == 'D') return true;       // Win+D
    if (win && !ctrl && !alt && !shift && vk == 'L') return true;       // Win+L

    // ═══════════════════════════════════════════
    // Category 2: Window / desktop switching
    // ═══════════════════════════════════════════
    if (alt && !ctrl && !shift && !win && vk == VK_TAB)     return true; // Alt+Tab
    if (alt && !ctrl && !shift && !win && vk == VK_ESCAPE)  return true; // Alt+Esc
    if (alt && !ctrl && !shift && !win && vk == VK_SPACE)   return true; // Alt+Space
    if (win && !ctrl && !alt && !shift && vk == VK_TAB)     return true; // Win+Tab
    if (win && ctrl && !alt && !shift && vk == 'D')         return true; // Win+Ctrl+D
    if (win && ctrl && !alt && !shift && vk == VK_RIGHT)    return true; // Win+Ctrl+→
    if (win && ctrl && !alt && !shift && vk == VK_LEFT)     return true; // Win+Ctrl+←
    if (win && !ctrl && !alt && !shift && vk == VK_RIGHT)   return true; // Win+→
    if (win && !ctrl && !alt && !shift && vk == VK_LEFT)    return true; // Win+←
    if (win && !ctrl && !alt && !shift && vk == VK_UP)      return true; // Win+↑
    if (win && !ctrl && !alt && !shift && vk == VK_DOWN)    return true; // Win+↓

    // ═══════════════════════════════════════════
    // Category 3: Launch applications / features
    // ═══════════════════════════════════════════
    if (win && !ctrl && !alt && !shift && vk == 'E')  return true;  // Win+E
    if (win && !ctrl && !alt && !shift && vk == 'P')  return true;  // Win+P
    if (win && !ctrl && !alt && !shift && vk == 'I')  return true;  // Win+I
    if (win && !ctrl && !alt && !shift && vk == 'K')  return true;  // Win+K
    if (win && !ctrl && !alt && !shift && vk == 'A')  return true;  // Win+A
    if (win && !ctrl && !alt && !shift && vk == 'S')  return true;  // Win+S
    if (win && !ctrl && !alt && !shift && vk == 'Q')  return true;  // Win+Q
    if (win && !ctrl && !alt && !shift && vk == 'F')  return true;  // Win+F
    if (win && !ctrl && !alt && !shift && vk == 'G')  return true;  // Win+G
    if (win && !ctrl && !alt && !shift && vk == 'V')  return true;  // Win+V
    if (win && !ctrl && !alt && !shift && vk == 'W')  return true;  // Win+W
    if (win && !ctrl && !alt && !shift && vk == 'Z')  return true;  // Win+Z
    // Win+0 through Win+9
    if (win && !ctrl && !alt && !shift && vk >= '0' && vk <= '9') return true;
    // Win+.
    if (win && !ctrl && !alt && !shift && vk == VK_OEM_PERIOD) return true;
    // Win+;
    if (win && !ctrl && !alt && !shift && vk == VK_OEM_1)      return true;
    if (win && !ctrl && !alt &&  shift && vk == VK_OEM_1)      return true;

    // ═══════════════════════════════════════════
    // Category 4: Accessibility features
    // ═══════════════════════════════════════════
    if (win && !ctrl && !alt && !shift && vk == 'U')    return true; // Win+U
    if (win &&  ctrl && !alt && !shift && vk == 'O')    return true; // Win+Ctrl+O (OSK)
    if (win && !ctrl && !alt && !shift && vk == VK_OEM_PLUS)  return true; // Win+=
    if (win && !ctrl && !alt &&  shift && vk == VK_OEM_PLUS)  return true; // Win++

    // High contrast: Alt+Shift+PrintScreen
    if (alt && shift && !ctrl && !win && vk == VK_SNAPSHOT) return true;

    // ═══════════════════════════════════════════
    // Category 5: IME / input language switching
    // ═══════════════════════════════════════════
    if (win && !ctrl && !alt && !shift && vk == VK_SPACE)  return true; // Win+Space
    if (alt && !ctrl &&  shift && !win)                    return true; // Alt+Shift  (block Alt+Shift alone regardless of vk)
    if (ctrl && !alt &&  shift && !win)                    return true; // Ctrl+Shift (block Ctrl+Shift alone regardless of vk)
    // Ctrl+Shift+F10: IME context menu
    if (ctrl && shift && !alt && !win && vk == VK_F10)     return true;

    // ═══════════════════════════════════════════
    // Category 6: System control / power
    // ═══════════════════════════════════════════
    if (alt && !ctrl && !shift && !win && vk == VK_F4)       return true; // Alt+F4
    if (win && !ctrl && !alt && !shift && vk == VK_SNAPSHOT) return true; // Win+PrintScreen
    if (ctrl && alt && !shift && !win && vk == VK_CANCEL)    return true; // Ctrl+Alt+Break

    // ═══════════════════════════════════════════
    // Additional: Clipboard operations
    // ═══════════════════════════════════════════
    if (ctrl && !alt && !shift && !win) {
        switch (vk) {
        case 'C': case 'V': case 'X': case 'Z': case 'A':
            return true;
        }
    }
    // Ctrl+Tab / Ctrl+Shift+Tab
    if (ctrl && !alt && !win && vk == VK_TAB) return true;

    // ═══════════════════════════════════════════
    // Additional: Isolated modifier keys
    // ═══════════════════════════════════════════
    // Win key alone
    if (!ctrl && !alt && !shift && (vk == VK_LWIN || vk == VK_RWIN)) return true;
    // Ctrl+Esc (duplicate of Win key behavior)
    if (ctrl && !alt && !shift && !win && vk == VK_ESCAPE) return true;

    return false;
}

// ──────────────────────────────────────────────
// Check if a key is a normal typing key allowed for password entry.
// ShouldBlock is checked BEFORE this, so dangerous combos are already filtered.
// ──────────────────────────────────────────────
static bool IsTypingKey(DWORD vk) {
    switch (vk) {
    case VK_BACK:
    case VK_RETURN:
    case VK_DELETE:
    case VK_LEFT:
    case VK_RIGHT:
    case VK_HOME:
    case VK_END:
    case VK_TAB:
    case VK_CAPITAL:
    case VK_INSERT:
    case VK_SHIFT:
    case VK_LSHIFT:
    case VK_RSHIFT:
    case VK_CONTROL:
    case VK_LCONTROL:
    case VK_RCONTROL:
    case VK_MENU:
    case VK_LMENU:
    case VK_RMENU:
        return true;
    default:
        break;
    }
    if (vk >= 'A' && vk <= 'Z') return true;
    if (vk >= '0' && vk <= '9') return true;
    if (vk == VK_SPACE) return true;
    if (vk == VK_OEM_MINUS || vk == VK_OEM_PLUS) return true;
    if (vk == VK_OEM_COMMA || vk == VK_OEM_PERIOD) return true;
    if (vk >= VK_OEM_1 && vk <= VK_OEM_8) return true;
    if (vk == VK_OEM_102) return true;
    if (vk == VK_DECIMAL || vk == VK_SUBTRACT || vk == VK_ADD) return true;
    if (vk == VK_MULTIPLY || vk == VK_DIVIDE) return true;
    return false;
}

// ──────────────────────────────────────────────
// Low-level keyboard hook callback
// ──────────────────────────────────────────────
// Sticky Keys / Toggle Keys prevention: track consecutive Shift / NumLock presses
// System triggers: Shift×5 → Sticky Keys, NumLock×5sec → Toggle Keys
static DWORD g_stickyFamily = 0;  // VK_SHIFT family or VK_NUMLOCK
static int   g_stickyCount  = 0;

// Returns the "family" for sticky-keys counting — all Shift keys share one family
static DWORD StickyFamily(DWORD vk) {
    if (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT) return VK_SHIFT;
    if (vk == VK_NUMLOCK) return VK_NUMLOCK;
    return 0;
}

static LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode != HC_ACTION) {
        return CallNextHookEx(nullptr, nCode, wParam, lParam);
    }

    KBDLLHOOKSTRUCT* pKb = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);
    DWORD vk = pKb->vkCode;

    bool isDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
    if (!isDown) {
        return CallNextHookEx(nullptr, nCode, wParam, lParam);
    }

    // ── Sticky Keys / Toggle Keys / Filter Keys prevention ──
    DWORD family = StickyFamily(vk);
    if (family) {
        if (family == g_stickyFamily) {
            g_stickyCount++;
        } else {
            g_stickyFamily = family;
            g_stickyCount = 1;
        }
        if (g_stickyCount >= 5) {
            return 1; // Swallow the 5th consecutive press
        }
    } else {
        g_stickyFamily = 0;
        g_stickyCount  = 0;
    }

    bool ctrl  = IsKeyDown(VK_CONTROL);
    bool alt   = IsKeyDown(VK_MENU);
    bool shift = IsKeyDown(VK_SHIFT);
    bool win   = IsKeyDown(VK_LWIN) || IsKeyDown(VK_RWIN);

    // Step 1: Always block known dangerous shortcuts
    if (ShouldBlockKey(vk, ctrl, alt, shift, win)) {
        return 1;
    }

    // Step 2: If focus is on the password edit, allow typing keys through
    HWND hFocus = GetFocus();
    if (hFocus == g_hPasswordEdit && g_hPasswordEdit != nullptr) {
        if (IsTypingKey(vk)) {
            return CallNextHookEx(nullptr, nCode, wParam, lParam);
        }
    }

    // Step 3: Block everything else
    return 1;
}

void InstallKeyboardHook() {
    g_hKeyboardHook = SetWindowsHookExW(
        WH_KEYBOARD_LL,
        LowLevelKeyboardProc,
        GetModuleHandleW(nullptr),
        0
    );
}

void UninstallKeyboardHook() {
    if (g_hKeyboardHook) {
        UnhookWindowsHookEx(g_hKeyboardHook);
        g_hKeyboardHook = nullptr;
    }
}

// ──────────────────────────────────────────────
// Low-level mouse hook
// ──────────────────────────────────────────────

static HHOOK g_hMouseHook = nullptr;

// Check whether the mouse cursor is within the password edit control's rect
static bool IsCursorInPasswordArea(const POINT& pt) {
    if (!g_hPasswordEdit || !IsWindowVisible(g_hPasswordEdit)) return false;

    RECT rc;
    GetWindowRect(g_hPasswordEdit, &rc);

    // Expand the rect slightly to include the surrounding area (unlock button above/below)
    int paddingV = 60;  // vertical padding to include button
    int paddingH = 10;
    rc.left   -= paddingH;
    rc.right  += paddingH;
    rc.top    -= paddingV;
    rc.bottom += paddingV;

    return PtInRect(&rc, pt);
}

static LRESULT CALLBACK LowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode != HC_ACTION) {
        return CallNextHookEx(nullptr, nCode, wParam, lParam);
    }

    MSLLHOOKSTRUCT* pMs = reinterpret_cast<MSLLHOOKSTRUCT*>(lParam);
    POINT pt = pMs->pt;

    switch (wParam) {
    // Right button — always block
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_NCRBUTTONDOWN:
    case WM_NCRBUTTONUP:
    // Middle button — always block
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
    case WM_NCMBUTTONDOWN:
    case WM_NCMBUTTONUP:
    // Side buttons (X buttons) — always block
    case WM_XBUTTONDOWN:
    case WM_XBUTTONUP:
    case WM_NCXBUTTONDOWN:
    case WM_NCXBUTTONUP:
        return 1;

    // Mouse wheel — only allow in password area
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
        if (IsCursorInPasswordArea(pt)) {
            return CallNextHookEx(nullptr, nCode, wParam, lParam);
        }
        return 1;

    // Left button: always allow — the lock screen is fullscreen TOPMOST
    // so clicks cannot reach background windows regardless
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONUP:
        return CallNextHookEx(nullptr, nCode, wParam, lParam);

    default:
        break;
    }

    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

void InstallMouseHook() {
    g_hMouseHook = SetWindowsHookExW(
        WH_MOUSE_LL,
        LowLevelMouseProc,
        GetModuleHandleW(nullptr),
        0
    );
}

void UninstallMouseHook() {
    if (g_hMouseHook) {
        UnhookWindowsHookEx(g_hMouseHook);
        g_hMouseHook = nullptr;
    }
}
