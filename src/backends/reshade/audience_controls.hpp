#pragma once
#include <Windows.h>
#include <array>
#include <string>

namespace twinmeleon {
// Explicit layout and finite-frame diagnostic commands.
class audience_controls {
public:
    enum class request { none, player_full_a, player_full_b, player_full_sbs, pixel_capture };
    ~audience_controls() {
        for (auto event : events_) if (event) CloseHandle(event);
    }
    bool initialize(const std::wstring& prefix) {
        constexpr std::array suffixes{L".PlayerFullA", L".PlayerFullB", L".PlayerFullSbs", L".PixelCapture"};
        bool complete = true;
        for (unsigned i = 0; i < events_.size(); ++i) {
            events_[i] = CreateEventW(nullptr, FALSE, FALSE, (prefix + suffixes[i]).c_str());
            complete = complete && events_[i] != nullptr;
        }
        return complete;
    }
    request poll() const {
        for (unsigned i = 0; i < events_.size(); ++i)
            if (events_[i] && WaitForSingleObject(events_[i], 0) == WAIT_OBJECT_0)
                return static_cast<request>(i + 1);
        return request::none;
    }
private:
    std::array<HANDLE, 4> events_{};
};
}
