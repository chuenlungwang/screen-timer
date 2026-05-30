#include "registry.h"
#include <windows.h>
#include <shlobj.h>
#include <string>

static const wchar_t* REG_KEY   = L"ScreenTimer";
static const wchar_t* RUN_PATH  = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run";

static std::wstring GetAppDataDir() {
    WCHAR path[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, path))) {
        return std::wstring(path) + L"\\ScreenTimer";
    }
    return L"";
}

bool InstallAutoStart() {
    // First, copy ourselves to a persistent location
    std::wstring destPath = InstallToAppData();
    if (destPath.empty()) return false;

    HKEY hKey;
    LONG result = RegOpenKeyExW(HKEY_CURRENT_USER, RUN_PATH, 0, KEY_SET_VALUE, &hKey);
    if (result != ERROR_SUCCESS) return false;

    result = RegSetValueExW(hKey, REG_KEY, 0, REG_SZ,
        reinterpret_cast<const BYTE*>(destPath.c_str()),
        static_cast<DWORD>((destPath.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(hKey);
    return result == ERROR_SUCCESS;
}

bool UninstallAutoStart() {
    HKEY hKey;
    LONG result = RegOpenKeyExW(HKEY_CURRENT_USER, RUN_PATH, 0, KEY_SET_VALUE, &hKey);
    if (result != ERROR_SUCCESS) return false;

    result = RegDeleteValueW(hKey, REG_KEY);
    RegCloseKey(hKey);
    return result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND;
}

std::wstring InstallToAppData() {
    std::wstring dir = GetAppDataDir();
    if (dir.empty()) return L"";

    std::wstring binDir = dir + L"\\bin";
    CreateDirectoryW(dir.c_str(), nullptr);
    CreateDirectoryW(binDir.c_str(), nullptr);

    std::wstring dest = binDir + L"\\ScreenTimer.exe";

    WCHAR selfPath[MAX_PATH];
    GetModuleFileNameW(nullptr, selfPath, MAX_PATH);

    // Skip if already in the target location
    if (_wcsicmp(selfPath, dest.c_str()) == 0) return dest;

    if (!CopyFileW(selfPath, dest.c_str(), FALSE)) return L"";

    return dest;
}
