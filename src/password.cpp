#include "password.h"
#include <windows.h>
#include <wincrypt.h>
#include <string>
#include <cstdio>

static PasswordManager g_passwordManager;

void SetPasswordHash(const std::wstring& hexHash) {
    std::string narrow(hexHash.begin(), hexHash.end());
    g_passwordManager.SetHash(narrow);
}

bool ValidatePassword(const std::wstring& input) {
    return g_passwordManager.Validate(input);
}

void PasswordManager::SetHash(const std::string& hexHash) {
    m_passwordHash = hexHash;
}

bool PasswordManager::Validate(const std::wstring& input) const {
    if (input.empty() || m_passwordHash.empty()) return false;

    // Convert wide string to UTF-8
    int utf8Len = WideCharToMultiByte(CP_UTF8, 0, input.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string utf8Input(utf8Len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, input.c_str(), -1, &utf8Input[0], utf8Len, nullptr, nullptr);
    if (!utf8Input.empty() && utf8Input.back() == '\0') {
        utf8Input.pop_back();
    }

    std::string inputHash = ComputeSHA256(utf8Input);
    return ConstantTimeCompare(inputHash, m_passwordHash);
}

std::string PasswordManager::ComputeSHA256(const std::string& input) const {
    HCRYPTPROV hProv = 0;
    HCRYPTHASH hHash = 0;
    std::string result;

    if (!CryptAcquireContextW(&hProv, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) {
        return "";
    }

    if (!CryptCreateHash(hProv, CALG_SHA_256, 0, 0, &hHash)) {
        CryptReleaseContext(hProv, 0);
        return "";
    }

    if (!CryptHashData(hHash, reinterpret_cast<const BYTE*>(input.c_str()),
                       static_cast<DWORD>(input.size()), 0)) {
        CryptDestroyHash(hHash);
        CryptReleaseContext(hProv, 0);
        return "";
    }

    BYTE hash[32] = {};
    DWORD hashLen = sizeof(hash);
    if (CryptGetHashParam(hHash, HP_HASHVAL, hash, &hashLen, 0)) {
        char buf[3];
        for (DWORD i = 0; i < hashLen; i++) {
            snprintf(buf, sizeof(buf), "%02x", hash[i]);
            result += buf;
        }
    }

    CryptDestroyHash(hHash);
    CryptReleaseContext(hProv, 0);
    return result;
}

bool PasswordManager::ConstantTimeCompare(const std::string& a, const std::string& b) const {
    if (a.size() != b.size()) return false;
    int diff = 0;
    for (size_t i = 0; i < a.size(); i++) {
        diff |= (static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b[i]));
    }
    return diff == 0;
}
