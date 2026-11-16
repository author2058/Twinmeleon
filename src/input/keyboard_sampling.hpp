#pragma once
#include <array>

namespace twinmeleon
{
struct keyboard_selection
{
    std::array<bool, 256> requested = {};
    void include(unsigned int key) noexcept
    {
        if (key != 0 && key < requested.size()) requested[key] = true;
    }
    void include_all() noexcept { requested.fill(true); }
};

template<class Query>
std::array<bool, 256> sample_selected_keyboard(bool focused,
    const keyboard_selection &selection, Query &&query) noexcept
{
    std::array<bool, 256> keys = {};
    if (focused)
        for (unsigned int key = 0; key < keys.size(); ++key)
            if (selection.requested[key]) keys[key] = query(key);
    return keys;
}
} // namespace twinmeleon
