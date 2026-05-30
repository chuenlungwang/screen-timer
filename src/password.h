#pragma once
#include <string>

void SetPasswordHash(const std::wstring& hexHash);
bool ValidatePassword(const std::wstring& input);

class PasswordManager {
public:
    void SetHash(const std::string& hexHash);
    bool Validate(const std::wstring& input) const;

private:
    std::string ComputeSHA256(const std::string& input) const;
    bool ConstantTimeCompare(const std::string& a, const std::string& b) const;

    std::string m_passwordHash;
};
