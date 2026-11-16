#pragma once
#include <array>

namespace twinmeleon
{
class keyboard_snapshot
{
public:
    void update(const std::array<bool, 256> &keys, bool focused) noexcept
    {
        previous_ = current_;
        current_ = focused ? keys : std::array<bool, 256>{};
        focused_ = focused;
    }
    bool focused() const noexcept { return focused_; }
    bool is_key_down(unsigned int key) const noexcept
    { return key < current_.size() && current_[key]; }
    bool is_key_pressed(unsigned int key) const noexcept
    { return is_key_down(key) && !previous_[key]; }
    bool down(unsigned int key, unsigned int modifiers = 0) const noexcept
    { return chord(current_, key, modifiers); }
    bool pressed(unsigned int key, unsigned int modifiers = 0) const noexcept
    { return down(key, modifiers) && !chord(previous_, key, modifiers); }
private:
    static bool chord(const std::array<bool, 256> &keys, unsigned int key, unsigned int modifiers) noexcept
    {
        const unsigned int held = (keys[0x11] ? 1U : 0U) |
            (keys[0x10] ? 2U : 0U) | (keys[0x12] ? 4U : 0U);
        return key < keys.size() && keys[key] && held == modifiers;
    }
    std::array<bool, 256> current_ = {}, previous_ = {};
    bool focused_ = false;
};
} // namespace twinmeleon
