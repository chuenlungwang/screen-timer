#pragma once
#include <windows.h>
#include <string>

// Custom message posted when the correct password is entered
#define WM_UNLOCK (WM_APP + 1)

// Control IDs
#define IDC_PASSWORD_EDIT   1001
#define IDC_UNLOCK_BTN      1002
#define IDC_ERROR_TEXT      1003
#define IDC_MSG_TEXT        1004
#define IDC_COUNTDOWN_TEXT  1005

// Timer IDs
#define TIMER_KEEPALIVE     2001
#define TIMER_HIDE_ERROR    2002
#define TIMER_AUTO_RECOVER  2003

void EnterLockScreen(HINSTANCE hInstance,
                     const std::wstring& message,
                     int  maxRecoversToday,
                     ULONGLONG recoverDelayMs,
                     int* recoversUsedToday,
                     ULONGLONG lockElapsedMs = 0);
void ExitLockScreen();
void SetLockBackground(const std::wstring& path);
