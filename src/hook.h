#pragma once
#include <windows.h>

// ── Keyboard hook ──
void InstallKeyboardHook();
void UninstallKeyboardHook();
bool ShouldBlockKey(DWORD vkCode, bool ctrl, bool alt, bool shift, bool win);

// ── Mouse hook ──
void InstallMouseHook();
void UninstallMouseHook();

// ── Shared state ──
void SetPasswordEditWnd(HWND hEdit);
HWND GetPasswordEditWnd();
