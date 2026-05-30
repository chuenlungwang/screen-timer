#include "config.h"
#include <windows.h>
#include <shlobj.h>
#include <string>
#include <vector>
#include <cstdio>

static std::wstring GetConfigDir() {
    WCHAR appData[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))) {
        return std::wstring(appData) + L"\\ScreenTimer";
    }
    return L".";
}

static std::wstring GetConfigPath() {
    return GetConfigDir() + L"\\config.ini";
}

// Parse "W6-2,W7-3" → autoRecoverMax[6]=2, autoRecoverMax[0]=3
// d: 1=Mon..7=Sun  →  sysDay = d % 7  →  SYSTEMTIME.wDayOfWeek
static void ParseAutoRecoverDays(const std::wstring& val, int outMax[7]) {
    size_t pos = 0;
    while (pos < val.size()) {
        if (val[pos] == L' ' || val[pos] == L',') { pos++; continue; }
        if (val[pos] != L'W' && val[pos] != L'w') break;
        pos++;
        int d = 0;
        while (pos < val.size() && val[pos] >= L'0' && val[pos] <= L'9') {
            d = d * 10 + (val[pos] - L'0');
            pos++;
        }
        if (d < 1 || d > 7) break;
        if (pos >= val.size() || val[pos] != L'-') break;
        pos++;
        int n = 0;
        while (pos < val.size() && val[pos] >= L'0' && val[pos] <= L'9') {
            n = n * 10 + (val[pos] - L'0');
            pos++;
        }
        if (n < 0 || n > 99) break;
        int sysDay = d % 7;  // 1→1(Mon)..6→6(Sat), 7→0(Sun)
        outMax[sysDay] = n;
    }
}

static void ApplyDefaults(AppConfig& cfg) {
    cfg.timeoutMs    = 30ULL * 1000;
    cfg.passwordHash = L"03ac674216f3e15c761ee1a5e255f067953623c8b388b4459e13f978d7c846f4";
    cfg.bgImagePath  = L"res/lock-screen.jpg";
    cfg.lockMessage  = L"使用时间已到，请休息一下。";
    for (int i = 0; i < 7; i++) cfg.autoRecoverMax[i] = 0;
    cfg.autoRecoverDelayMs = 5ULL * 1000;
}

// ── Read entire file as wide string using Win32 API ──
static std::wstring ReadFileAsWide(const std::wstring& path) {
    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return L"";

    DWORD size = GetFileSize(hFile, nullptr);
    if (size == INVALID_FILE_SIZE || size == 0) {
        CloseHandle(hFile);
        return L"";
    }

    // Read as UTF-8 bytes, then convert to wide string
    std::string utf8(size, '\0');
    DWORD bytesRead = 0;
    ReadFile(hFile, &utf8[0], size, &bytesRead, nullptr);
    CloseHandle(hFile);

    int wideLen = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    std::wstring result(wideLen, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, &result[0], wideLen);
    if (!result.empty() && result.back() == L'\0') result.pop_back();
    return result;
}

// ── Write string as UTF-8 to file using Win32 API ──
static bool WriteFileAsUtf8(const std::wstring& path, const std::string& content) {
    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_WRITE, 0,
                               nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    DWORD written = 0;
    WriteFile(hFile, content.c_str(), static_cast<DWORD>(content.size()), &written, nullptr);
    CloseHandle(hFile);
    return written == content.size();
}

static std::wstring Trim(const std::wstring& s) {
    size_t b = s.find_first_not_of(L" \t\r\n");
    if (b == std::wstring::npos) return L"";
    size_t e = s.find_last_not_of(L" \t\r\n");
    return s.substr(b, e - b + 1);
}

// ── Parse a simple INI value from file content ──
static bool ParseIniValue(const std::wstring& content,
                          const std::wstring& section,
                          const std::wstring& key,
                          std::wstring& out) {
    std::wstring currentSection;
    size_t pos = 0;
    while (pos < content.size()) {
        // Extract one line
        size_t nl = content.find(L'\n', pos);
        if (nl == std::wstring::npos) nl = content.size();
        std::wstring line = Trim(content.substr(pos, nl - pos));
        pos = nl + 1;

        if (line.empty() || line[0] == L';' || line[0] == L'#') continue;

        if (line[0] == L'[' && line.back() == L']') {
            currentSection = line.substr(1, line.size() - 2);
            continue;
        }

        if (currentSection != section) continue;

        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;

        std::wstring k = Trim(line.substr(0, eq));
        if (k != key) continue;

        out = Trim(line.substr(eq + 1));
        return true;
    }
    return false;
}

// ── Convert wide string to UTF-8 bytes ──
static std::string WideToUtf8(const std::wstring& ws) {
    if (ws.empty()) return "";
    int len = WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string result(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), -1, &result[0], len, nullptr, nullptr);
    if (!result.empty() && result.back() == '\0') result.pop_back();
    return result;
}

// ── Build INI content as UTF-8 ──
static std::string BuildIniContent(const AppConfig& cfg) {
    WCHAR buf[32];
    swprintf(buf, 32, L"%llu", cfg.timeoutMs / 1000);

    std::string out;
    out += "[screen-timer]\n";
    out += "password_hash = " + WideToUtf8(cfg.passwordHash) + "\n";
    out += "timeout_seconds = ";
    out += std::string(buf, buf + wcslen(buf));
    out += "\n";
    out += "lock_bg_image = " + WideToUtf8(cfg.bgImagePath) + "\n";
    out += "lock_message = " + WideToUtf8(cfg.lockMessage) + "\n";

    // Serialize auto_recover_days: W1-n,W6-m,...
    std::wstring days;
    for (int sysDay = 0; sysDay < 7; sysDay++) {
        if (cfg.autoRecoverMax[sysDay] > 0) {
            int configDay = (sysDay == 0) ? 7 : sysDay;
            if (!days.empty()) days += L",";
            days += L"W" + std::to_wstring(configDay) + L"-"
                      + std::to_wstring(cfg.autoRecoverMax[sysDay]);
        }
    }
    out += "auto_recover_days = " + WideToUtf8(days) + "\n";

    swprintf(buf, 32, L"%llu", cfg.autoRecoverDelayMs / 1000);
    out += "auto_recover_delay_seconds = ";
    out += std::string(buf, buf + wcslen(buf));
    out += "\n";

    return out;
}

static bool WriteIniFile(const std::wstring& filePath, const AppConfig& cfg) {
    std::wstring dir = GetConfigDir();
    CreateDirectoryW(dir.c_str(), nullptr);

    std::string content = BuildIniContent(cfg);
    return WriteFileAsUtf8(filePath, content);
}

bool LoadConfig(AppConfig& cfg) {
    std::wstring path = GetConfigPath();

    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        ApplyDefaults(cfg);
        SaveConfig(cfg);
        return true;
    }

    ApplyDefaults(cfg);

    std::wstring content = ReadFileAsWide(path);
    if (content.empty()) return true; // use defaults if file is empty

    std::wstring val;

    if (ParseIniValue(content, L"screen-timer", L"timeout_seconds", val)) {
        int secs = _wtoi(val.c_str());
        if (secs > 0 && secs <= 86400) {
            cfg.timeoutMs = static_cast<ULONGLONG>(secs) * 1000;
        }
    }

    if (ParseIniValue(content, L"screen-timer", L"password_hash", val)) {
        if (val.size() == 64) {
            cfg.passwordHash = val;
        }
    }

    if (ParseIniValue(content, L"screen-timer", L"lock_bg_image", val)) {
        cfg.bgImagePath = val;
    }

    if (ParseIniValue(content, L"screen-timer", L"lock_message", val)) {
        if (!val.empty()) {
            cfg.lockMessage = val;
        }
    }

    if (ParseIniValue(content, L"screen-timer", L"auto_recover_days", val)) {
        ParseAutoRecoverDays(val, cfg.autoRecoverMax);
    }

    if (ParseIniValue(content, L"screen-timer", L"auto_recover_delay_seconds", val)) {
        int secs = _wtoi(val.c_str());
        if (secs > 0 && secs <= 86400) {
            cfg.autoRecoverDelayMs = static_cast<ULONGLONG>(secs) * 1000;
        }
    }

    return true;
}

bool SaveConfig(const AppConfig& cfg) {
    return WriteIniFile(GetConfigPath(), cfg);
}

bool SetPassword(const std::wstring& plainPassword) {
    HCRYPTPROV hProv = 0;
    HCRYPTHASH hHash = 0;
    std::wstring hexHash;

    if (!CryptAcquireContextW(&hProv, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT))
        return false;
    if (!CryptCreateHash(hProv, CALG_SHA_256, 0, 0, &hHash)) {
        CryptReleaseContext(hProv, 0);
        return false;
    }

    int utf8Len = WideCharToMultiByte(CP_UTF8, 0, plainPassword.c_str(), -1,
                                      nullptr, 0, nullptr, nullptr);
    std::string utf8(utf8Len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, plainPassword.c_str(), -1, &utf8[0], utf8Len, nullptr, nullptr);
    if (!utf8.empty() && utf8.back() == '\0') utf8.pop_back();

    if (!CryptHashData(hHash, reinterpret_cast<const BYTE*>(utf8.c_str()),
                       static_cast<DWORD>(utf8.size()), 0)) {
        CryptDestroyHash(hHash);
        CryptReleaseContext(hProv, 0);
        return false;
    }

    BYTE hash[32];
    DWORD hashLen = sizeof(hash);
    if (CryptGetHashParam(hHash, HP_HASHVAL, hash, &hashLen, 0)) {
        WCHAR buf[3];
        for (DWORD i = 0; i < hashLen; i++) {
            swprintf(buf, 3, L"%02x", hash[i]);
            hexHash += buf;
        }
    }

    CryptDestroyHash(hHash);
    CryptReleaseContext(hProv, 0);

    if (hexHash.size() != 64) return false;

    AppConfig cfg;
    LoadConfig(cfg);
    cfg.passwordHash = hexHash;
    return SaveConfig(cfg);
}

// ── Runtime state persistence ──

static std::wstring GetStatePath() {
    return GetConfigDir() + L"\\state.dat";
}

ULONGLONG GetUtcFileTime() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    return (static_cast<ULONGLONG>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

void SaveRuntimeState(const RuntimeState& st) {
    std::string out;
    out += "[runtime-state]\n";

    WCHAR buf[64];
    swprintf(buf, 64, L"%04d-%02d-%02d", st.stateYear, st.stateMonth, st.stateDay);
    out += "state_date = " + WideToUtf8(buf) + "\n";

    swprintf(buf, 64, L"%llu", st.totalRunSeconds);
    out += "total_run_seconds = ";
    out += std::string(buf, buf + wcslen(buf)) + "\n";

    out += "was_locked = ";
    out += st.wasLocked ? "1\n" : "0\n";

    swprintf(buf, 64, L"%llu", st.lockStartedUtc);
    out += "lock_started_utc = ";
    out += std::string(buf, buf + wcslen(buf)) + "\n";

    swprintf(buf, 64, L"%d", st.autoRecoverUsed);
    out += "auto_recover_used = ";
    out += std::string(buf, buf + wcslen(buf)) + "\n";

    WriteFileAsUtf8(GetStatePath(), out);
}

bool LoadRuntimeState(RuntimeState& st) {
    std::wstring path = GetStatePath();
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return false;
    }

    std::wstring content = ReadFileAsWide(path);
    if (content.empty()) return false;

    std::wstring val;

    if (ParseIniValue(content, L"runtime-state", L"state_date", val)) {
        int y, m, d;
        if (swscanf(val.c_str(), L"%d-%d-%d", &y, &m, &d) == 3) {
            st.stateYear  = y;
            st.stateMonth = m;
            st.stateDay   = d;
        }
    }

    if (ParseIniValue(content, L"runtime-state", L"total_run_seconds", val)) {
        st.totalRunSeconds = std::stoull(val);
    }

    if (ParseIniValue(content, L"runtime-state", L"was_locked", val)) {
        st.wasLocked = (val == L"1");
    }

    if (ParseIniValue(content, L"runtime-state", L"lock_started_utc", val)) {
        st.lockStartedUtc = std::stoull(val);
    }

    if (ParseIniValue(content, L"runtime-state", L"auto_recover_used", val)) {
        st.autoRecoverUsed = _wtoi(val.c_str());
    }

    return true;
}
