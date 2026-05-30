# 屏幕时间限制工具 — 分阶段实现计划

每个阶段独立可验证，后一阶段在前一阶段基础上增量构建。

---

## Phase 1：最小闭环 — 计时器 + 锁屏 + 密码解锁

**目标**：启动后开始倒计时，倒计时归零弹出全屏锁屏窗口，输入正确密码后解除锁定并重置计时器。这是整个工具的最小可跑闭环。

### 实现内容

**1.1 项目骨架**
- 创建 `src/` 目录及所有 `.h` / `.cpp` 空文件
- 创建 `Makefile`（MSVC nmake），支持 `nmake` 编译、`nmake clean` 清理、`nmake test` 测试运行

**1.2 计时引擎 (`timer.h/cpp`)**
- `TimerEngine` 类
- `Init(timeoutMs)`：记录 `m_bootTick = GetTickCount64()`，存储超时阈值
- `ElapsedMs()`：`GetTickCount64() - m_bootTick`
- `HasTimedOut()`：`ElapsedMs() >= m_lockThreshold`
- `Reset()`：`m_bootTick = GetTickCount64()`
- 开发期默认阈值设为 **30 秒**（`timeout_minutes = 0.5`），通过 `#define` 或常量控制

**1.3 锁屏 UI (`lockscreen.h/cpp`，单屏版)**
- 注册窗口类：`WS_POPUP`、`WS_EX_TOPMOST`、黑色画刷背景
- 全屏覆盖：`GetSystemMetrics(SM_CXSCREEN/SM_CYSCREEN)`
- 子控件（居中布局）：
  - 提示文案 Static："使用时间已到，请休息一下。"
  - 密码输入框 Edit：`ES_PASSWORD` 星号回显、`ES_CENTER` 居中
  - 解锁按钮 Button："解锁"
  - 错误提示 Static：红色文字，初始隐藏
- `EnterLockScreen()`：创建窗口，进入嵌套消息循环
- `ExitLockScreen()`：销毁窗口，退出嵌套循环

**1.4 密码校验 (`password.h/cpp`)**
- `PasswordManager` 类
- 硬编码 SHA-256 哈希（开发期默认密码 `1234`）
- `Validate(input)`：SHA-256 哈希比对，恒定时间比较
- 密码正确 → `PostMessage(WM_UNLOCK)` 退出嵌套循环
- 密码错误 → 清空输入框、显示错误提示、3 秒后隐藏、焦点回到输入框

**1.5 主入口 (`main.cpp`)**
- `WinMain` 入口
- 初始化 `TimerEngine`（30 秒超时）
- 创建隐藏消息窗口
- 1 秒定时器轮询 `HasTimedOut()`
- 超时 → `EnterLockScreen()` → `ExitLockScreen()` → `timer.Reset()` → 循环

### 验证方式

1. 启动程序，进程在后台运行，无可见窗口
2. 等待 30 秒后屏幕变全黑，显示提示文案、密码框、解锁按钮
3. 密码框输入字符回显为 `*`
4. 输入错误密码点击解锁 → 显示红色"密码错误"，输入框清空，3 秒后错误提示消失
5. 输入正确密码 `1234` 点击解锁 → 锁屏消失
6. 30 秒后再次锁屏（计时已重置）
7. `nmake clean` 清理构建产物，`nmake` 重新编译

### 关键文件

`Makefile`、`main.cpp`、`timer.h/cpp`、`lockscreen.h/cpp`、`password.h/cpp`

---

## Phase 2：基础快捷键拦截

**目标**：锁屏期间拦截 Alt+Tab、Win 键、Alt+F4、Ctrl+Esc，防止切换窗口。

### 实现内容

- `hook.h/cpp`：`SetWindowsHookEx(WH_KEYBOARD_LL)` 安装全局键盘钩子
- `LowLevelKeyboardProc` 回调中识别 4 个组合键，返回 1 丢弃
- 进入锁屏时 `InstallHooks()`，退出锁屏时 `UninstallHooks()`
- 密码输入框获得焦点时放行字母数字键、退格、回车

### 验证方式

1. 锁屏期间按 Alt+Tab → 无反应
2. 锁屏期间按 Win 键 → 开始菜单不弹出
3. 锁屏期间按 Alt+F4 → 锁屏窗口不关闭
4. 锁屏期间按 Ctrl+Esc → 开始菜单不弹出
5. 仍可在密码框中正常输入字符和回车

### 关键文件

`hook.h/cpp`，修改 `lockscreen.h/cpp`

---

## Phase 3：完整快捷键拦截（PRD P1.1 全部规则）

**目标**：锁屏期间拦截 PRD P1.1 节列出的所有快捷键。

### 实现内容

- `ShouldBlock()` 规则查找表：40+ 条规则，按 PRD 六大分类逐一实现
- 进程终止类：Ctrl+Shift+Esc、Win+R、Win+X、Win+D、Win+L
- 窗口/桌面切换类：Alt+Esc、Alt+Space、Win+Tab、Win+Ctrl+D、Win+Ctrl+←→、Win+←→↑↓
- 启动应用类：Win+E、Win+数字键(0-9)、Win+P/I/K/A/S/Q/F/G/V/W/Z
- 辅助功能类：Win+U、Win+Ctrl+O、Win+=/+、Shift×5、右 Shift 长按、Num Lock 长按、Alt+Shift+PrintScreen
- 输入法类：Win+Space、Alt+Shift、Ctrl+Shift、Ctrl+Shift+F10
- 系统控制类：Alt+F4、Win+PrintScreen、Ctrl+Alt+Break
- 剪贴板类：Ctrl+C/V/X/Z/A、Ctrl+Tab

### 验证方式

逐类测试，每类抽检 2-3 个快捷键：
1. 锁屏期间逐一按下上表中各快捷键 → 均无反应
2. 密码输入框正常输入不受影响
3. 解锁后所有快捷键恢复正常

### 关键文件

修改 `hook.h/cpp`（`ShouldBlock` 规则表）

---

## Phase 4：鼠标与触控拦截

**目标**：锁屏期间拦截右键、中键、侧键，防止弹出上下文菜单或触发宏。

### 实现内容

- `SetWindowsHookEx(WH_MOUSE_LL)` 安装全局鼠标钩子
- `LowLevelMouseProc` 中拦截：`WM_RBUTTONDOWN/UP`、`WM_MBUTTONDOWN/UP`、`WM_XBUTTONDOWN/UP`、`WM_NCRBUTTONDOWN/UP`、`WM_NCMBUTTONDOWN/UP`
- 滚轮消息：仅在密码框区域内放行，其他区域丢弃
- 拦截 Shift×5、右 Shift 长按、Num Lock 长按（在键盘钩子中额外处理）

### 验证方式

1. 锁屏期间右键点击屏幕任意位置 → 无上下文菜单
2. 锁屏期间按鼠标侧键 → 无反应
3. 锁屏期间在密码框外滚动滚轮 → 无反应
4. 锁屏期间在密码框内滚动滚轮 → 正常

### 关键文件

修改 `hook.h/cpp`（新增 `LowLevelMouseProc`）

---

## Phase 5：多显示器全覆盖

**目标**：系统连接多个显示器时，每个屏幕都显示全屏遮罩，密码框仅出现在主显示器。

### 实现内容

- `EnumDisplayMonitors` 枚举所有显示器，获取每个的 `RECT`
- 为每个显示器创建独立的 `WS_EX_TOPMOST` 全屏窗口
- 主显示器窗口：包含密码框、解锁按钮、提示文案、背景
- 副屏窗口：纯黑色遮罩，同样拦截所有键盘鼠标输入
- `MonitorInfo` 结构体数组全局管理

### 验证方式

1. 连接第二个显示器（或使用 HDMI 虚拟插头/模拟器）
2. 锁屏时两个屏幕均变黑
3. 密码框仅出现在主显示器
4. 副屏上的鼠标点击和键盘输入均被拦截
5. 拔掉副屏后，下次锁屏不再为已移除的显示器创建窗口

### 关键文件

修改 `lockscreen.h/cpp`（多屏管理）

---

## Phase 6：窗口焦点保护

**目标**：确保锁屏窗口始终在最顶层并获得焦点，任何应用无法覆盖。

### 实现内容

- 保活定时器：`SetTimer(200ms)` → `SetWindowPos(HWND_TOPMOST, ...)`
- 焦点定时器：`SetTimer(500ms)` → 检测焦点，若不在密码框则 `SetFocus()` 抢回
- `ClipCursor()` 将光标限制在主显示器密码框区域内
- 密码框失焦事件 (`EN_KILLFOCUS`) 自动重新 `SetFocus()`
- 每个显示器窗口独立运行保活定时器

### 验证方式

1. 锁屏期间确认锁屏保持最前，任务栏被完全遮挡
2. 锁屏期间尝试用其他程序覆盖锁屏 → 锁屏始终保持最顶层
3. 鼠标无法移出密码框所在区域
4. 密码框始终拥有输入焦点

### 关键文件

修改 `lockscreen.h/cpp`（定时器保活、ClipCursor）

---

## Phase 7：自定义背景图片

**目标**：锁屏支持显示配置文件指定的背景图片，而非纯黑。

### 实现内容

- GDI+ 初始化 (`GdiplusStartup`)
- `BackgroundImage` 类：加载指定路径图片，失败返回 `false`
- `WM_PAINT` 中：有图片则 Stretch/Fill 铺满窗口，无图片则纯黑画刷填充
- 图片拉伸使用 `InterpolationModeHighQualityBicubic`
- 每个显示器窗口独立绘制各自区域的背景

### 验证方式

1. 硬编码指定一张存在的 JPG/PNG 图片路径 → 锁屏显示该图片拉伸铺满
2. 硬编码指定不存在的路径 → 回退纯黑背景，不崩溃
3. 图片上正确叠加显示密码框、解锁按钮、提示文案

### 关键文件

新增 `BackgroundImage` 类（可并入 `lockscreen.h/cpp`），修改 `WM_PAINT` 处理

---

## Phase 8：配置文件系统

**目标**：密码、超时时长、背景图路径、提示文案均可通过 config.ini 配置。

### 实现内容

- `config.h/cpp`：读取 `%APPDATA%\ScreenTimer\config.ini`
- 支持字段：`password_hash`、`timeout_minutes`、`lock_bg_image`、`lock_message`、`enable_process_guardian`
- 首次运行自动生成默认配置文件（含默认密码 `1234` 的 SHA-256 哈希）
- 解析失败时使用内置默认值，不崩溃
- 密码变更：通过命令行参数 `--set-password <new_password>` 更新哈希

### 验证方式

1. 首次运行 → `%APPDATA%\ScreenTimer\config.ini` 自动生成
2. 修改 `timeout_minutes = 1` → 1 分钟后锁屏
3. 修改 `lock_message` → 锁屏界面显示自定义文案
4. 修改 `lock_bg_image` → 锁屏显示指定图片
5. 删除配置文件 → 下次运行按默认值运行
6. `ScreenTimer.exe --set-password 123456` → 密码更新

### 关键文件

`config.h/cpp`，修改 `main.cpp`、`password.h/cpp`、`lockscreen.h/cpp`

---

## Phase 9：开机静默自启动

**目标**：程序随 Windows 用户登录自动在后台运行，无托盘图标，无命令行窗口。

### 实现内容

- `registry.h/cpp`：`EnableAutoStart()` 写入 `HKCU\...\Run` 注册表键
- 编译目标 `/SUBSYSTEM:WINDOWS`，无控制台窗口
- 后台时使用 `HWND_MESSAGE` 仅消息窗口，不创建可见窗口
- 命令行参数 `--install` 写入注册表 + 复制自身到 `%APPDATA%\ScreenTimer\`；`--uninstall` 移除注册表项

### 验证方式

1. 运行 `ScreenTimer.exe --install` → 注册表出现 ScreenTimer 键
2. 注销或重启 Windows → 登录后 ScreenTimer 进程自动运行（任务管理器可见）
3. 任务栏无图标、无托盘图标
4. 运行 `ScreenTimer.exe --uninstall` → 注册表键删除，下次登录不再自启
5. 正常使用至超时 → 锁屏触发

### 关键文件

`registry.h/cpp`，修改 `main.cpp`

---

## Phase 10：锁屏前预警通知

**目标**：剩余 5 分钟和 1 分钟时，右下角弹出不可交互的 Toast 提醒。

### 实现内容

- `toast.h/cpp`：创建 `WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE` 的 Popup 窗口
- 右下角定位，`SystemParametersInfo(SPI_GETWORKAREA)` 获取工作区
- 纯文本 Static 控件，不可点击、不可交互
- 10 秒后自动关闭（`SetTimer`）
- 5 分钟和 1 分钟各触发一次（通过 `hasShown5MinWarning` / `hasShown1MinWarning` 标志位防止重复）

### 验证方式

1. 将超时设为 6 分钟 → 第 1 分钟时右下角出现 Toast "还有 5 分钟..."
2. 第 5 分钟时右下角出现 Toast "还有 1 分钟..."
3. Toast 不可点击，10 秒后自动消失
4. Toast 不抢走当前焦点（全屏游戏不会因此最小化）

### 关键文件

`toast.h/cpp`，修改 `main.cpp`

---

## Phase 11：进程守护

**目标**：主进程被强杀时，守护进程在 500ms 内自动重启主进程。

### 实现内容

- `guardian.h/cpp`：`CreateGuardianProcess()` 带上 `--guardian` 参数启动守护进程
- 守护进程模式：隐藏运行，`WaitForSingleObject(hMainProcess, 500)` 轮询
- 检测到主进程退出 → `CreateProcess` 重新启动主进程
- 主进程同样监控守护进程存活状态
- 两进程通过 Named Mutex 实现单实例保证

### 验证方式

1. 启动程序 → 任务管理器可见 ScreenTimer.exe（主进程）和 ScreenTimer.exe --guardian（守护进程）
2. 用任务管理器结束主进程 → 500ms 内主进程自动重新启动
3. 再次锁屏 → 功能完整，计时不丢失（基于 GetTickCount64）
4. 结束守护进程 → 主进程自动重启守护进程
5. 同时结束两个进程 → 保护终止（预期行为，电源按键场景的已知限制）

### 关键文件

`guardian.h/cpp`，修改 `main.cpp`

---

## Phase 12：SAS 缓解与注册表锁定

**目标**：锁屏期间通过注册表禁用任务管理器、快速用户切换，降低 SAS 绕过风险。

### 实现内容

- `ApplyLockdownRegistry()`：写入 `DisableTaskMgr = 1`、`HideFastUserSwitching = 1`
- `RestoreLockdownRegistry()`：锁屏退出时恢复为 `0`
- 异常退出保护：程序退出前在 `WM_QUERYENDSESSION` / `WM_ENDSESSION` 中恢复注册表
- `--uninstall` 命令确保恢复所有注册表修改

### 验证方式

1. 锁屏期间按 Ctrl+Shift+Esc → 任务管理器不弹出
2. 锁屏期间按 Ctrl+Alt+Del → SAS 界面中"任务管理器"选项灰色不可用
3. 输入正确密码解锁后 → 任务管理器可正常打开
4. 程序被强制结束后手动运行 `--uninstall` → 注册表恢复正常
5. 锁屏期间按 Win+L → 无反应（已在 Phase 3 键盘拦截中覆盖）

### 关键文件

修改 `registry.h/cpp`，修改 `lockscreen.h/cpp`（进入/退出时调用）

---

## Phase 13：收尾 — 错误处理、边界场景、安装部署

**目标**：完善异常处理，确保所有边界场景有合理的回退策略。

### 实现内容

- 单实例检查：`CreateMutex("Global\\ScreenTimer_SingleInstance")`，重复启动则静默退出
- 配置文件不存在/格式错误 → 使用默认值
- GDI+ 初始化失败 → 跳过图片，仅纯黑背景
- 钩子安装失败 → 重试 3 次，仍失败则弹 MessageBox 退出
- 显示器枚举失败 → 回退单屏
- `WM_QUERYENDSESSION` → 恢复注册表，允许关机
- 所有注册表操作失败不阻塞核心流程
- 日志记录：`%APPDATA%\ScreenTimer\screen-timer.log`（可配置关闭）

### 验证方式

1. 同时启动两个实例 → 第二个静默退出
2. 删除配置文件 → 程序正常运行，使用默认值
3. 指定无效背景图路径 → 锁屏显示纯黑背景
4. 系统关机 → 程序正常退出，注册表恢复
5. 日志文件记录关键事件（启动、锁屏、解锁、退出）

### 关键文件

修改 `main.cpp`、`config.h/cpp`、`lockscreen.h/cpp`

---

## 进度总览

```
Phase  1  ■═══ 计时器 + 锁屏 + 密码解锁 + Makefile  ← 最小闭环
Phase  2  ■═══ 基础快捷键拦截 (4 个)
Phase  3  ■═══ 完整快捷键拦截 (40+ 个)               ← 安全核心
Phase  4  ■═══ 鼠标触控拦截
Phase  5  ■═══ 多显示器全覆盖
Phase  6  ■═══ 窗口焦点保护                           ← 防御加固
Phase  7  ■═══ 自定义背景图片
Phase  8  ■═══ 配置文件系统                           ← 可配置化
Phase  9  ■═══ 开机静默自启动
Phase 10  ■═══ 锁屏前预警通知                         ← 体验优化
Phase 11  ■═══ 进程守护
Phase 12  ■═══ SAS 缓解注册表锁定
Phase 13  ■═══ 错误处理与收尾
```

每个 Phase 完成后，前序 Phase 的功能应保持正常（回归验证）。
