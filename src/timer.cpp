#include "timer.h"

void TimerEngine::Init(ULONGLONG timeoutMs, ULONGLONG alreadyElapsedMs) {
    m_bootTick = GetTickCount64() - alreadyElapsedMs;
    m_lockThreshold = timeoutMs;
    m_isLocked = false;
}

ULONGLONG TimerEngine::ElapsedMs() const {
    return GetTickCount64() - m_bootTick;
}

ULONGLONG TimerEngine::RemainingMs() const {
    ULONGLONG elapsed = ElapsedMs();
    return (elapsed >= m_lockThreshold) ? 0 : (m_lockThreshold - elapsed);
}

bool TimerEngine::HasTimedOut() const {
    return ElapsedMs() >= m_lockThreshold;
}

void TimerEngine::Reset() {
    m_bootTick = GetTickCount64();
}

void TimerEngine::SetLocked(bool locked) {
    m_isLocked = locked;
}

bool TimerEngine::IsLocked() const {
    return m_isLocked;
}
