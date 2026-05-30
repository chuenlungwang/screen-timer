# Windows 屏幕时间限制工具 — 技术规格文档

## 1. 技术栈与开发环境

| 项目 | 选型 |
|------|------|
| 语言 | C++17 |
| UI 框架 | Win32 API + GDI+ (背景图片渲染) |
| 编译器 | MinGW-w64 (GCC 13+) / MSVC (Visual Studio 2022) 双工具链兼容 |
| 目标平台 | Windows 10 1809+ / Windows 11 (x64) |
| 依赖库 | 仅系统内置 DLL（无第三方依赖） |
| 子系统 | Windows (`/SUBSYSTEM:WINDOWS`) |
| 字符集 | Unicode (UTF-16 LE wide string) |

---

## 2. 项目文件结构

```
screen-timer/
├── src/
│   ├── main.cpp                  # 入口，WinMain，命令行解析，单实例检查
│   ├── config.h / .cpp           # 配置文件读写
│   ├── timer.h / .cpp            # 计时引擎
│   ├── lockscreen.h / .cpp       # 锁屏 UI 窗口类（含多屏管理）
│   ├── hook.h / .cpp             # 键盘/鼠标底层钩子
│   ├── password.h / .cpp         # 密码哈希与校验
│   ├── guardian.h / .cpp         # 进程守护（双进程互监控）
│   ├── toast.h / .cpp            # 右下角预警通知窗口
│   ├── registry.h / .cpp         # 注册表工具（自启动、DisableTaskMgr 等）
│   └── resource.rc / resource.h  # 资源文件（图标等）
├── config.ini                    # 用户配置文件（密码、时长、背景图等）
└── Makefile                    # 构建配置
```

---

## 3. 配置文件格式 (config.ini)

```
[screen-timer]
password_hash = <SHA-256 hex, 64 chars>
timeout_minutes = 30
lock_bg_image = C:\path\to\image.jpg       ; 可选，不填则为纯黑背景
lock_message = 使用时间已到，请休息一下。   ; 锁屏提示文案
enable_process_guardian = 1                 ; 1=启用进程守护, 0=关闭
```

### 3.1 配置读取流程

1. 启动时按以下顺序查找配置文件：
   - `%APPDATA%\ScreenTimer\config.ini`
   - 可执行文件同目录 `config.ini`
2. 若两个路径均不存在配置文件，使用内置默认值（30 分钟超时，纯黑背景，默认提示文案）
3. 首次运行时，自动在 `%APPDATA%\ScreenTimer\` 目录下生成包含随机初始密码的配置文件模板
4. 密码以 SHA-256 哈希存储，从不明文保存

### 3.2 密码哈希生成

```cpp
// 伪代码
std::wstring HashPassword(const std::wstring& plain) {
    // 1. 将 UTF-16LE 明文转为 UTF-8 字节序列
    // 2. 调用 BCryptHash() 或 CryptoAPI CryptHashData() 计算 SHA-256
    // 3. 输出为 64 字符小写十六进制字符串
}
```

密码仅在首次配置或用户主动修改时从输入明文计算哈希并写入配置。运行时校验时，将用户输入再次哈希后与配置文件中的哈希比对。

---

## 4. 模块 1：计时引擎 (timer.h/cpp)

### 4.1 数据模型

```cpp
class TimerEngine {
private:
    ULONGLONG m_bootTick;       // 进程启动时 GetTickCount64() 快照
    ULONGLONG m_lockThreshold;  // 锁定阈值，单位毫秒（默认 30 * 60 * 1000 = 1800000）
    bool      m_isLocked;       // 当前是否处于锁屏状态

public:
    void     Init(ULONGLONG timeoutMs);
    ULONGLONG ElapsedMs() const;   // 当前已过毫秒数
    ULONGLONG RemainingMs() const; // 剩余毫秒数，已超时则返回 0
    bool     HasTimedOut() const;  // 是否已超时
    void     Reset();              // 重置计时起点 = 当前 GetTickCount64()
    void     SetLocked(bool v);
    bool     IsLocked() const;
};
```

### 4.2 计时算法

```
ElapsedMs = GetTickCount64() - m_bootTick
```

- `GetTickCount64()` 返回系统自启动以来的毫秒数，不受用户修改系统时间影响
- 进程重启时，`m_bootTick` 会被重新初始化，意味着计时会"重置"。这是 PRD 提到的已知折衷：重启进程重新计时，但开机时间的相对约束仍然生效
- `RemainingMs()` = `max(0, m_lockThreshold - ElapsedMs())`
- 主循环以 1 秒为周期轮询 `HasTimedOut()`，超时则触发锁屏

### 4.3 主轮询逻辑 (main.cpp 伪代码)

```cpp
int WINAPI WinMain(...) {
    // 单实例检查（Named Mutex）
    // 读取配置
    // 注册自启动
    // 启动守护进程

    TimerEngine timer;
    timer.Init(timeoutMs);

    // 消息循环
    while (GetMessage(&msg, nullptr, 0, 0)) {
        if (!timer.IsLocked() && timer.HasTimedOut()) {
            timer.SetLocked(true);
            EnterLockScreen();  // 阻塞直到输入正确密码
            timer.Reset();
            timer.SetLocked(false);
            ExitLockScreen();
        }

        // 预警检查（剩余 5 分钟 / 1 分钟）
        if (!timer.IsLocked() && ShouldShowWarning(timer.RemainingMs())) {
            ShowToast(timer.RemainingMs());
        }

        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return 0;
}
```

---

## 5. 模块 2：锁屏 UI (lockscreen.h/cpp)

### 5.1 窗口类注册

```cpp
// 窗口类属性
WNDCLASSEXW wc = {};
wc.cbSize        = sizeof(WNDCLASSEXW);
wc.lpfnWndProc   = LockScreenWndProc;
wc.hInstance     = hInstance;
wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);  // 默认黑色背景
wc.lpszClassName = L"ScreenTimerLockScreen";
wc.style         = CS_HREDRAW | CS_VREDRAW;
```

### 5.2 窗口创建参数

```cpp
HWND hWnd = CreateWindowExW(
    WS_EX_TOPMOST        // 始终置顶
    | WS_EX_NOACTIVATE   // 不激活（防止抢夺焦点时闪烁）
    | WS_EX_TOOLWINDOW,  // 不显示在 Alt+Tab 列表中
    wc.lpszClassName,
    L"",                 // 无标题
    WS_POPUP,            // 无边框、无标题栏、无系统菜单
    screenRect.left,
    screenRect.top,
    screenRect.right - screenRect.left,
    screenRect.bottom - screenRect.top,
    nullptr, nullptr, hInstance, nullptr
);
```

### 5.3 多显示器枚举

```cpp
struct MonitorInfo {
    HMONITOR hMonitor;
    RECT     rcMonitor;   // 屏幕矩形（虚拟坐标）
    HWND     hWnd;         // 该屏幕上的遮罩窗口句柄
    bool     isPrimary;    // 是否为主显示器
};

std::vector<MonitorInfo> g_monitors;

BOOL CALLBACK MonitorEnumProc(HMONITOR hMon, HDC, LPRECT rc, LPARAM) {
    MonitorInfo mi;
    mi.hMonitor  = hMon;
    mi.rcMonitor = *rc;
    mi.isPrimary = (g_monitors.empty()); // 第一台枚举的视为主显示器
    g_monitors.push_back(mi);
    return TRUE;
}

void CreateAllLockWindows(HINSTANCE hInst, const std::wstring& bgImagePath, const std::wstring& message) {
    g_monitors.clear();
    EnumDisplayMonitors(nullptr, nullptr, MonitorEnumProc, 0);

    for (size_t i = 0; i < g_monitors.size(); i++) {
        HWND hWnd = CreateLockWindow(hInst, g_monitors[i]);
        g_monitors[i].hWnd = hWnd;

        if (g_monitors[i].isPrimary) {
            // 主显示器：创建密码输入框和解锁按钮作为子窗口
            CreatePasswordControls(hWnd, hInst, message);
        }
        // 所有显示器窗口均载入背景图片或纯黑画刷
        LoadBackgroundImage(hWnd, bgImagePath);
        ShowWindow(hWnd, SW_SHOWMAXIMIZED);
    }
}
```

### 5.4 背景图片渲染 (GDI+)

```cpp
#include <gdiplus.h>
#pragma comment(lib, "gdiplus.lib")

class BackgroundImage {
private:
    Gdiplus::Image* m_pImage;
    bool            m_hasImage;

public:
    BackgroundImage(const std::wstring& path) : m_pImage(nullptr), m_hasImage(false) {
        if (!path.empty()) {
            m_pImage = new Gdiplus::Image(path.c_str());
            m_hasImage = (m_pImage->GetLastStatus() == Gdiplus::Ok);
        }
    }

    ~BackgroundImage() { delete m_pImage; }

    void Draw(HDC hdc, const RECT& rc) {
        Gdiplus::Graphics g(hdc);
        if (m_hasImage && m_pImage) {
            // Stretch/Fill：铺满整个矩形，不保留宽高比
            g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            g.DrawImage(m_pImage,
                Gdiplus::Rect(rc.left, rc.top,
                              rc.right - rc.left,
                              rc.bottom - rc.top));
        } else {
            // 回退：纯黑色填充
            Gdiplus::SolidBrush black(Gdiplus::Color(255, 0, 0, 0));
            g.FillRectangle(&black, rc.left, rc.top,
                            rc.right - rc.left,
                            rc.bottom - rc.top);
        }
    }
};
```

背景图片在每个锁屏窗口的 `WM_PAINT` 消息中绘制。

### 5.5 密码控件布局

所有交互控件作为主显示器锁屏窗口的子窗口创建，不创建独立对话框：

```cpp
void CreatePasswordControls(HWND hParent, HINSTANCE hInst, const std::wstring& message) {
    RECT rc;
    GetClientRect(hParent, &rc);
    int cx = rc.right - rc.left;
    int cy = rc.bottom - rc.top;

    // 提示文案 Static 控件 — 居中偏上
    int msgY = cy / 2 - 80;
    HWND hMsg = CreateWindowW(L"STATIC", message.c_str(),
        WS_CHILD | WS_VISIBLE | SS_CENTER,
        cx / 2 - 200, msgY, 400, 40,
        hParent, nullptr, hInst, nullptr);
    // 设置白色文字
    // 设置合适字体 (CreateFontIndirect)

    // 密码输入框 Edit 控件 — 居中
    int editY = cy / 2 - 20;
    HWND hEdit = CreateWindowW(L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_BORDER | ES_PASSWORD | ES_CENTER,
        cx / 2 - 150, editY, 300, 30,
        hParent, (HMENU)IDC_PASSWORD_EDIT, hInst, nullptr);

    // 解锁按钮 Button 控件 — 居中偏下
    int btnY = cy / 2 + 30;
    HWND hBtn = CreateWindowW(L"BUTTON", L"解锁",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        cx / 2 - 60, btnY, 120, 36,
        hParent, (HMENU)IDC_UNLOCK_BTN, hInst, nullptr);

    // 错误提示 Static 控件 — 按钮下方（初始隐藏）
    HWND hError = CreateWindowW(L"STATIC", L"密码错误，请重试",
        WS_CHILD | SS_CENTER,
        cx / 2 - 200, btnY + 50, 400, 24,
        hParent, (HMENU)IDC_ERROR_TEXT, hInst, nullptr);
    // 设置红色文字，初始 ShowWindow(SW_HIDE)
}
```

### 5.6 窗口保活定时器

```cpp
// WM_CREATE 中
SetTimer(hWnd, TIMER_KEEPALIVE, 200, nullptr);   // 200ms
SetTimer(hWnd, TIMER_REFOCUS, 500, nullptr);      // 500ms

// WM_TIMER 中
case TIMER_KEEPALIVE:
    SetWindowPos(hWnd, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOSENDCHANGING);
    break;

case TIMER_REFOCUS:
    // 确保密码框拥有焦点
    HWND hEdit = GetDlgItem(hWnd, IDC_PASSWORD_EDIT);
    if (GetFocus() != hEdit) {
        SetFocus(hEdit);
    }
    break;
```

### 5.7 锁屏进入/退出流程

```
EnterLockScreen():
    1. 读配置获取背景图路径和提示文案
    2. EnumDisplayMonitors → 为每个屏幕创建锁屏窗口
    3. 主屏窗口创建 Edit/Button/Static 子控件
    4. 所有窗口 ShowWindow(SW_SHOWMAXIMIZED)
    5. InstallHooks() —— 安装 WH_KEYBOARD_LL + WH_MOUSE_LL
    6. ClipCursor(&mainScreenRect)
    7. DisableTaskMgr(true) —— 写注册表
    8. DisableFastUserSwitching(true)
    9. 进入嵌套消息循环（阻塞式，直到密码正确）

LockScreenMessageLoop():
    while (GetMessage(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_UNLOCK) {  // 自定义消息，密码正确时 Post
            break;
        }
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

ExitLockScreen():
    1. EnableFastUserSwitching —— 恢复注册表
    2. DisableTaskMgr(false) —— 恢复注册表
    3. ClipCursor(nullptr) —— 释放光标限制
    4. UninstallHooks()
    5. 销毁所有锁屏窗口
    6. 返回主消息循环
```

---

## 6. 模块 3：输入拦截 (hook.h/cpp)

### 6.1 钩子安装

```cpp
static HHOOK g_hKeyboardHook = nullptr;
static HHOOK g_hMouseHook    = nullptr;

void InstallHooks() {
    g_hKeyboardHook = SetWindowsHookExW(
        WH_KEYBOARD_LL,
        LowLevelKeyboardProc,
        GetModuleHandle(nullptr),
        0
    );
    g_hMouseHook = SetWindowsHookExW(
        WH_MOUSE_LL,
        LowLevelMouseProc,
        GetModuleHandle(nullptr),
        0
    );
}

void UninstallHooks() {
    if (g_hKeyboardHook) { UnhookWindowsHookEx(g_hKeyboardHook); g_hKeyboardHook = nullptr; }
    if (g_hMouseHook)    { UnhookWindowsHookEx(g_hMouseHook);    g_hMouseHook    = nullptr; }
}
```

### 6.2 键盘钩子回调 — 拦截逻辑

```cpp
LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode != HC_ACTION) {
        return CallNextHookEx(nullptr, nCode, wParam, lParam);
    }

    KBDLLHOOKSTRUCT* pKb = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);

    // 仅处理 WM_KEYDOWN 和 WM_SYSKEYDOWN（按下事件）
    bool isDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);

    // 获取当前所有修饰键状态
    bool ctrl  = (GetAsyncKeyState(VK_CONTROL)  & 0x8000) != 0;
    bool alt   = (GetAsyncKeyState(VK_MENU)     & 0x8000) != 0;
    bool shift = (GetAsyncKeyState(VK_SHIFT)    & 0x8000) != 0;
    bool win   = (GetAsyncKeyState(VK_LWIN)     & 0x8000) != 0
              || (GetAsyncKeyState(VK_RWIN)     & 0x8000) != 0;

    DWORD vk = pKb->vkCode;

    // ═══════════════════════════════════════════
    // 规则 0：密码框内，放行可打印 ASCII 字符 + 退格 + 回车
    // ═══════════════════════════════════════════
    // 通过全局标识判断当前是否在密码输入框中
    // 注意：这里只对 WM_CHAR 可见的字符做判断，但 LL 钩子在 WM_CHAR 之前。
    // 实际方案：在 LL 钩子中，若窗口焦点在密码框内，则放行特定 vkCode；
    //           其他所有 vkCode 进入后续拦截规则判断。
    HWND hFocused = GetFocus();
    if (hFocused && GetDlgCtrlID(hFocused) == IDC_PASSWORD_EDIT) {
        // 密码框内白名单
        if (isDown) {
            // --- 允许的按键 ---
            // VK_BACK (0x08)
            // VK_RETURN (0x0D)
            // VK_DELETE (0x2E)
            // VK_LEFT, VK_RIGHT (光标移动)
            // 数字字母键 (0x30-0x39, 0x41-0x5A)
            // 标点键（通过 WM_CHAR 白名单再做一层过滤）
            if (vk == VK_BACK || vk == VK_RETURN || vk == VK_DELETE ||
                vk == VK_LEFT || vk == VK_RIGHT ||
                (vk >= 'A' && vk <= 'Z') ||
                (vk >= '0' && vk <= '9') ||
                vk == VK_SPACE ||
                vk == VK_OEM_MINUS || vk == VK_OEM_PLUS ||
                vk == VK_OEM_COMMA || vk == VK_OEM_PERIOD ||
                vk == VK_OEM_1 || vk == VK_OEM_2 || vk == VK_OEM_3 ||
                vk == VK_OEM_4 || vk == VK_OEM_5 || vk == VK_OEM_6 ||
                vk == VK_OEM_7 || vk == VK_OEM_8 ||
                vk == VK_OEM_102) {
                // 放行
                return CallNextHookEx(nullptr, nCode, wParam, lParam);
            }
        }
        // 密码框内的非白名单按键：拦截
        return 1;
    }

    // ═══════════════════════════════════════════
    // 锁屏全局拦截规则（仅处理 isDown = true）
    // ═══════════════════════════════════════════
    if (isDown) {
        // === 拦截组合键查找表 ===
        if (ShouldBlock(vk, ctrl, alt, shift, win)) {
            return 1;  // 丢弃消息
        }
    }

    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}
```

### 6.3 ShouldBlock 完整规则表

```cpp
struct BlockRule {
    DWORD vk;
    bool  ctrl, alt, shift, win;
};

// 注：仅列出需要额外条件的规则；以下以结构体数组形式维护
const BlockRule g_blockRules[] = {
    // ── 进程终止/系统控制 ──
    { VK_ESCAPE,   true,  false, true,  false },  // Ctrl+Shift+Esc → 拦截时转发去焦点
    // ... 注：Ctrl+Shift+Esc 的 vk 是 VK_ESCAPE (27)，需特殊处理
    // Ctrl+Alt+Del：此组合不会经过 LL 钩子，由 SAS 处理模块单独应对
    { 'R',         false, false, false, true  },  // Win+R
    { 'X',         false, false, false, true  },  // Win+X
    { 'D',         false, false, false, true  },  // Win+D
    { 'L',         false, false, false, true  },  // Win+L

    // ── 窗口/桌面切换 ──
    { VK_ESCAPE,   false, true,  false, false },  // Alt+Esc
    { VK_SPACE,    false, true,  false, false },  // Alt+Space
    { VK_TAB,      false, true,  false, false },  // Alt+Tab (已在 P1 常规拦截中覆盖)
    { VK_TAB,      false, false, false, true  },  // Win+Tab
    { 'D',         true,  false, false, true  },  // Win+Ctrl+D
    { VK_RIGHT,    true,  false, false, true  },  // Win+Ctrl+→
    { VK_LEFT,     true,  false, false, true  },  // Win+Ctrl+←
    { VK_RIGHT,    false, false, false, true  },  // Win+→
    { VK_LEFT,     false, false, false, true  },  // Win+←
    { VK_UP,       false, false, false, true  },  // Win+↑
    { VK_DOWN,     false, false, false, true  },  // Win+↓

    // ── 启动应用/功能 ──
    { 'E',         false, false, false, true  },  // Win+E
    { 'P',         false, false, false, true  },  // Win+P
    { 'I',         false, false, false, true  },  // Win+I
    { 'K',         false, false, false, true  },  // Win+K
    { 'A',         false, false, false, true  },  // Win+A
    { 'S',         false, false, false, true  },  // Win+S
    { 'Q',         false, false, false, true  },  // Win+Q
    { 'F',         false, false, false, true  },  // Win+F
    { 'G',         false, false, false, true  },  // Win+G
    { 'V',         false, false, false, true  },  // Win+V
    { 'W',         false, false, false, true  },  // Win+W
    { 'Z',         false, false, false, true  },  // Win+Z
    { VK_OEM_PERIOD, false, false, false, true }, // Win+.
    { VK_OEM_1,    false, false, true,  true  },  // Win+;
    // Win+数字键
    { '0',         false, false, false, true  }, { '1', false, false, false, true },
    { '2',         false, false, false, true  }, { '3', false, false, false, true },
    { '4',         false, false, false, true  }, { '5', false, false, false, true },
    { '6',         false, false, false, true  }, { '7', false, false, false, true },
    { '8',         false, false, false, true  }, { '9', false, false, false, true },

    // ── 辅助功能类 ──
    { 'U',         false, false, false, true  },  // Win+U
    { 'O',         true,  false, false, true  },  // Win+Ctrl+O (屏幕键盘)
    { VK_OEM_PLUS, false, false, false, true  },  // Win+= / Win++ (放大镜)
    // Shift×5 粘滞键：检测方式见下文 6.4

    // ── 输入法/语言切换 ──
    { VK_SPACE,    false, false, false, true  },  // Win+Space
    { VK_SHIFT,    false, true,  false, false },  // Alt+Shift
    { VK_SHIFT,    true,  false, false, false },  // Ctrl+Shift

    // ── 系统控制/电源 ──
    { VK_F4,       false, true,  false, false },  // Alt+F4
    { VK_SNAPSHOT, false, false, false, true  },  // Win+PrintScreen
    { VK_CANCEL,   true,  true,  false, false },  // Ctrl+Alt+Break (VK_CANCEL=0x03)

    // ── 剪贴板操作(密码框之外的全局拦截) ──
    { 'C',         true,  false, false, false },  // Ctrl+C
    { 'V',         true,  false, false, false },  // Ctrl+V
    { 'X',         true,  false, false, false },  // Ctrl+X
    { 'A',         true,  false, false, false },  // Ctrl+A
    { 'Z',         true,  false, false, false },  // Ctrl+Z
    { VK_TAB,      true,  false, false, false },  // Ctrl+Tab
    { VK_TAB,      true,  false, true,  false },  // Ctrl+Shift+Tab
};

bool ShouldBlock(DWORD vk, bool ctrl, bool alt, bool shift, bool win) {
    for (auto& rule : g_blockRules) {
        if (rule.vk == vk && rule.ctrl == ctrl &&
            rule.alt == alt && rule.shift == shift && rule.win == win) {
            return true;
        }
    }
    // 单独处理：任意 Win 键单独按下
    if (win && !ctrl && !alt && !shift &&
        (vk == VK_LWIN || vk == VK_RWIN)) {
        return true;
    }
    // 单独处理：Ctrl+Esc
    if (vk == VK_ESCAPE && ctrl && !alt && !shift && !win) {
        return true;
    }
    return false;
}
```

### 6.4 Shift 连按 5 次（粘滞键）检测

粘滞键由系统 `SendInput` 层面的连续 Shift 计数触发，`WH_KEYBOARD_LL` 可以拦截每次 Shift 按下，阻止事件传递到系统层：

```cpp
// 在 LowLevelKeyboardProc isDown 分支中
if (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT) {
    // 锁屏期间完全拦截所有 Shift 按下事件
    // 系统的 Shift×5 计数永远不会被触发
    return 1;
}
// 同理处理 Num Lock 长按、右 Shift 长按
if (vk == VK_NUMLOCK || vk == VK_RSHIFT) {
    return 1;
}
```

### 6.5 鼠标钩子回调

```cpp
LRESULT CALLBACK LowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode != HC_ACTION) {
        return CallNextHookEx(nullptr, nCode, wParam, lParam);
    }

    MSLLHOOKSTRUCT* pMs = reinterpret_cast<MSLLHOOKSTRUCT*>(lParam);

    switch (wParam) {
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_XBUTTONDOWN:   // 侧键
        case WM_XBUTTONUP:
        case WM_MBUTTONDOWN:   // 中键
        case WM_MBUTTONUP:
        case WM_NCMBUTTONDOWN: // 非客户区中键
        case WM_NCMBUTTONUP:
        case WM_NCRBUTTONDOWN: // 非客户区右键
        case WM_NCRBUTTONUP:
            return 1;          // 丢弃

        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL:
            // 检查光标是否在密码框区域内
            // 不在则丢弃
            if (!IsCursorInPasswordArea()) return 1;
            break;
    }

    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}
```

---

## 7. 模块 4：密码校验系统 (password.h/cpp)

### 7.1 类接口

```cpp
class PasswordManager {
private:
    std::wstring m_configHash; // 从配置读取的 SHA-256 哈希

public:
    bool LoadFromConfig(const std::wstring& configPath);
    bool Validate(const std::wstring& input) const;
    void SetNewPassword(const std::wstring& plain, const std::wstring& configPath);
};
```

### 7.2 校验流程

```
Validate(input):
    inputHash = SHA256(UTF8Encode(input))
    return constant_time_compare(inputHash, m_configHash)
```

使用恒定时间比较防止时序攻击：

```cpp
bool constant_time_compare(const std::wstring& a, const std::wstring& b) {
    if (a.size() != b.size()) return false;
    int diff = 0;
    for (size_t i = 0; i < a.size(); i++) {
        diff |= (a[i] ^ b[i]);
    }
    return diff == 0;
}
```

### 7.3 解锁响应流程 (WM_COMMAND 处理)

```cpp
case WM_COMMAND:
    if (LOWORD(wParam) == IDC_UNLOCK_BTN || 
        (LOWORD(wParam) == IDC_PASSWORD_EDIT && HIWORD(wParam) == EN_UPDATE && 
         /* 检测到 Enter 键 */)) {
        // 点击"解锁"按钮或密码框按回车
        WCHAR buf[256];
        GetDlgItemText(hWnd, IDC_PASSWORD_EDIT, buf, 256);
        
        if (g_passwordManager.Validate(buf)) {
            // 密码正确
            CleanupAndExitLockScreen();  // 销毁窗口、卸载钩子、恢复注册表
            PostQuitMessage(0);          // 退出嵌套消息循环
        } else {
            // 密码错误
            SetDlgItemText(hWnd, IDC_PASSWORD_EDIT, L"");  // 清空输入框
            ShowWindow(GetDlgItem(hWnd, IDC_ERROR_TEXT), SW_SHOW);  // 显示错误提示
            SetTimer(hWnd, TIMER_HIDE_ERROR, 3000, nullptr);        // 3秒后隐藏错误提示
            SetFocus(GetDlgItem(hWnd, IDC_PASSWORD_EDIT));          // 焦点回到输入框
        }
    }
    break;

case WM_TIMER:
    if (wParam == TIMER_HIDE_ERROR) {
        ShowWindow(GetDlgItem(hWnd, IDC_ERROR_TEXT), SW_HIDE);
        KillTimer(hWnd, TIMER_HIDE_ERROR);
    }
    break;
```

---

## 8. 模块 5：开机自启动 (registry.h/cpp)

### 8.1 注册自启动

```cpp
bool EnableAutoStart(const std::wstring& exePath) {
    HKEY hKey;
    LONG result = RegOpenKeyExW(
        HKEY_CURRENT_USER,
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run",
        0, KEY_SET_VALUE, &hKey
    );
    if (result != ERROR_SUCCESS) return false;

    result = RegSetValueExW(
        hKey, L"ScreenTimer", 0, REG_SZ,
        reinterpret_cast<const BYTE*>(exePath.c_str()),
        static_cast<DWORD>((exePath.size() + 1) * sizeof(WCHAR))
    );
    RegCloseKey(hKey);
    return result == ERROR_SUCCESS;
}
```

### 8.2 静默运行

- 编译目标为 `/SUBSYSTEM:WINDOWS`，不创建控制台窗口
- `WinMain` 入口，无命令行输出
- 不创建托盘图标（`NOTIFYICONDATA`）
- 不在任务栏显示按钮：使用 `WS_EX_TOOLWINDOW` 扩展样式可使窗口不显示在任务栏。对于后台窗口（计时中），可创建一个隐藏的消息窗口 (`HWND_MESSAGE`) 作为消息泵的归属窗口

```cpp
// 后台运行时使用仅消息窗口
HWND hMsgWnd = CreateWindowExW(0, L"Static", L"ScreenTimerBg",
    WS_OVERLAPPED, 0, 0, 0, 0, HWND_MESSAGE, nullptr, hInstance, nullptr);
```

---

## 9. 模块 6：进程守护 (guardian.h/cpp)

### 9.1 架构

```
┌──────────────┐     Named Mutex      ┌──────────────┐
│  主进程       │◄────────────────────►│  守护进程     │
│  (计时+锁屏)  │   互相检测存活状态    │  (仅监控重启) │
└──────────────┘                      └──────────────┘
```

### 9.2 启动流程

```cpp
HANDLE CreateGuardianProcess() {
    // 获取当前可执行文件路径
    WCHAR exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);

    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {};
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    std::wstring cmdLine = std::wstring(L"\"") + exePath + L"\" --guardian";
    CreateProcessW(nullptr, cmdLine.data(), nullptr, nullptr, FALSE,
                   CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);

    CloseHandle(pi.hThread);
    return pi.hProcess;
}
```

### 9.3 互监控机制

```cpp
static const wchar_t* MAIN_MUTEX_NAME  = L"Global\\ScreenTimer_Main";
static const wchar_t* GUARDIAN_MUTEX_NAME = L"Global\\ScreenTimer_Guardian";

// 主进程
void GuardianWatchdog(HANDLE hGuardianProcess) {
    while (true) {
        DWORD waitResult = WaitForSingleObject(hGuardianProcess, 500);
        if (waitResult == WAIT_OBJECT_0) {
            // 守护进程已终止 → 重启守护进程
            hGuardianProcess = CreateGuardianProcess();
        }
    }
}

// 守护进程
void MainWatchdog(HANDLE hMainProcess) {
    while (true) {
        DWORD waitResult = WaitForSingleObject(hMainProcess, 500);
        if (waitResult == WAIT_OBJECT_0) {
            // 主进程已终止 → 重启主进程
            CreateMainProcess();
            // 注：重启后需重新获取 hMainProcess
        }
    }
}
```

### 9.4 命令行参数

| 参数 | 作用 |
|------|------|
| (无) | 正常启动，作为主进程运行，并自动启动守护进程 |
| `--guardian` | 以守护进程模式启动，静默监视主进程存活状态 |

---

## 10. 模块 7：预警通知 (toast.h/cpp)

### 10.1 窗口设计

```cpp
void ShowWarningToast(int remainingMinutes) {
    // 计算右下角位置
    RECT workArea;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);

    int w = 300, h = 80;
    int x = workArea.right - w - 20;
    int y = workArea.bottom - h - 20;

    HWND hToast = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        L"STATIC",
        std::format(L"还有 {} 分钟即将锁定屏幕，请保存进度。", remainingMinutes).c_str(),
        WS_POPUP | SS_CENTER | SS_CENTERIMAGE,
        x, y, w, h,
        nullptr, nullptr, hInstance, nullptr
    );

    // 圆角效果（可选，Windows 11）
    // ... 设置背景色为深灰 RGBA(40,40,40,240)

    ShowWindow(hToast, SW_SHOWNOACTIVATE);
    SetTimer(hToast, TIMER_TOAST_AUTO_CLOSE, 10000, nullptr); // 10 秒后关闭
}
```

### 10.2 关键属性

- `WS_EX_NOACTIVATE` — 显示时不抢占焦点（不打断全屏游戏）
- `WS_EX_TOOLWINDOW` — 不显示在任务栏
- 窗口不含任何按钮、链接和交互控件（纯 `STATIC` 控件只读文本）
- `WM_LBUTTONDOWN` / `WM_RBUTTONDOWN` 等消息直接返回 0，不提供默认处理

---

## 11. 模块 8：SAS 缓解措施 (registry.h/cpp 中实现)

### 11.1 锁屏时执行的注册表修改

```cpp
void ApplyLockdownRegistry() {
    // 1. 禁用任务管理器
    SetRegDWORD(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\System",
        L"DisableTaskMgr", 1);

    // 2. 隐藏快速用户切换
    SetRegDWORD(HKEY_LOCAL_MACHINE,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\System",
        L"HideFastUserSwitching", 1);
}
```

### 11.2 锁屏解除时恢复

```cpp
void RestoreLockdownRegistry() {
    SetRegDWORD(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\System",
        L"DisableTaskMgr", 0);

    SetRegDWORD(HKEY_LOCAL_MACHINE,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\System",
        L"HideFastUserSwitching", 0);
}
```

### 11.3 已知限制

- `Ctrl+Alt+Del` SAS 序列无法被应用层 `WH_KEYBOARD_LL` 拦截
- 在 Windows 家庭版中，组策略（gpedit.msc）不可用，仅注册表方案生效
- 物理电源按钮的长按强制关机（ACPI）不可拦截
- 若用户以管理员账户运行其他进程，注册表限制可能被绕过

---

## 12. 应用完整生命周期

```
[系统启动/用户登录]
        │
        ▼
[工具自启动] ──读注册表Run键──► WinMain()
        │
        ▼
[单实例检查] ──CreateMutex("ScreenTimer_SingleInstance")── 若已存在则退出
        │
        ▼
[读配置] ──config.ini── 若不存在则生成默认配置
        │
        ▼
[启动守护进程] ──CreateProcess(..., "--guardian")
        │
        ▼
[计时引擎启动] ──m_bootTick = GetTickCount64()
        │
        ▼
┌────────────────────────────────────────────┐
│              消息循环 (1秒轮询)              │
│                                              │
│  剩余 5min / 1min? ─► ShowWarningToast()    │
│                                              │
│  超时? ─► EnterLockScreen()                  │
│            ├─ 枚举显示器                      │
│            ├─ 创建全屏窗口(含背景图)           │
│            ├─ 安装钩子                        │
│            ├─ ClipCursor / 注册表锁定         │
│            ├─ 嵌套消息循环 [阻断]              │
│            │    ├─ 密码正确 → Post WM_UNLOCK  │
│            │    └─ 拦截所有非法输入            │
│            └─ ExitLockScreen()                │
│               ├─ 恢复注册表                   │
│               ├─ 卸载钩子                     │
│               ├─ ClipCursor(nullptr)          │
│               └─ 销毁所有锁屏窗口              │
│                                              │
│  密码正确 ─► timer.Reset() ─► 循环继续        │
└────────────────────────────────────────────┘
        │
        ▼
   [进程退出] ─► 恢复所有注册表项 ─► 通知守护进程退出
```

---

## 13. 错误处理与边界场景

| 场景 | 处理策略 |
|------|----------|
| 配置文件不存在 | 生成默认配置，提示用户设置密码 |
| 配置文件解析失败 | 使用内置默认值，记录日志 |
| 背景图片路径无效/格式不支持 | 回退为纯黑背景，GDI+ 加载失败不阻塞锁屏 |
| 注册表写入权限不足 | 重试一次，仍失败则跳过（记录日志），不影响核心锁屏功能 |
| 钩子安装失败 | 重试 3 次（间隔 100ms），仍失败则弹错误对话框并退出 |
| 显示器枚举失败 | 回退为单屏方案：GetSystemMetrics(SM_CXSCREEN/SM_CYSCREEN) |
| GDI+ 初始化失败 | 跳过图片渲染，仅使用纯色画刷 |
| EnumDisplayMonitors 返回 0 台 | 使用 GetDesktopWindow 尺寸作为唯一屏幕 |
| 守护进程启动失败 | 记录日志，主进程继续独立运行（单进程模式） |
| 系统即将关机 (WM_QUERYENDSESSION) | 立即恢复所有注册表修改，允许关机 |
| 系统休眠/睡眠恢复 | 计时不受影响（GetTickCount64 包含睡眠时间），此行为符合"绝对计时"设计意图 |

---

## 14. 构建配置

### Makefile (MinGW-w64 / GNU Make)

```makefile
CXX       = g++
CXXFLAGS  = -Wall -Wextra -O2 -std=c++17 -DUNICODE -D_UNICODE
LDFLAGS   = -mwindows -static
LDLIBS    = -ladvapi32 -lgdi32 -luser32 -lgdiplus

# 使用 mingw32-make -f Makefile 编译
# 支持 all / clean / test 三个目标
```

### 编译器选项

| 选项 | 说明 |
|------|------|
| `-Wall -Wextra` | 最高警告等级 |
| `-O2` | 发布优化 |
| `-std=c++17` | C++17 标准 |
| `-DUNICODE -D_UNICODE` | Unicode 构建 |
| `-mwindows` | Windows GUI 子系统（无控制台窗口） |
| `-static` | 静态链接 CRT，无运行时依赖 |
