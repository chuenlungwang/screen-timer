#pragma once
#include <windows.h>

class TimerEngine {
public:
    void Init(ULONGLONG timeoutMs, ULONGLONG alreadyElapsedMs = 0);
    ULONGLONG ElapsedMs() const;
    ULONGLONG RemainingMs() const;
    bool HasTimedOut() const;
    void Reset();
    void SetLocked(bool locked);
    bool IsLocked() const;

private:
    ULONGLONG m_bootTick = 0;
    ULONGLONG m_lockThreshold = 0;
    bool m_isLocked = false;
};
