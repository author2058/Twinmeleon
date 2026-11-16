#pragma once
#include <windows.h>
#include <system_error>

namespace twinmeleon::downstream_replay {

// The replay catalog is shared by the game's recording workers. Its measured
// contended SRW-lock path spends CPU backing off while its owner needs to run.
// Preserve recursive exclusion but park contenders without an application spin.
class replay_mutex final {
    CRITICAL_SECTION section_{};
public:
    replay_mutex() {
        if (!InitializeCriticalSectionEx(&section_, 0, 0))
            throw std::system_error(static_cast<int>(GetLastError()),
                std::system_category(), "Initialize replay critical section");
    }
    ~replay_mutex() { DeleteCriticalSection(&section_); }
    replay_mutex(const replay_mutex&) = delete;
    replay_mutex& operator=(const replay_mutex&) = delete;
    void lock() noexcept { EnterCriticalSection(&section_); }
    bool try_lock() noexcept { return TryEnterCriticalSection(&section_) != FALSE; }
    void unlock() noexcept { LeaveCriticalSection(&section_); }
};

}
