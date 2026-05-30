#pragma once
#include <string>

// Add this program to HKCU\...\Run for auto-start on user login
bool InstallAutoStart();

// Remove the auto-start registry entry
bool UninstallAutoStart();

// Copy the current executable to %APPDATA%\ScreenTimer\ and return the new path
std::wstring InstallToAppData();
