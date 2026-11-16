#pragma once
#include <atomic>

namespace twinmeleon
{
// Missing object-creation history cannot be repaired by a saved preference or
// an effect-runtime recreation. Start only at product registration.
class startup_observation_policy
{
public:
    void start(bool enabled) noexcept { active_.store(enabled, std::memory_order_release); }
    void disable() noexcept { active_.store(false, std::memory_order_release); }
    bool active() const noexcept { return active_.load(std::memory_order_acquire); }
    bool restart_required(bool requested) const noexcept { return requested && !active(); }

private:
    std::atomic<bool> active_{false};
};
}
