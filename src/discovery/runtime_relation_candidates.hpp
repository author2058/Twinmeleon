#pragma once

#include <array>
#include <cstddef>

namespace twinmeleon
{

// Retains every resource that can satisfy a relation until a later cluster
// establishes which one actually continues down the same resource path.
template <typename Key, typename Holder, std::size_t Capacity>
class runtime_relation_candidates
{
public:
    bool add(Key resource) noexcept
    {
        if (resource == nullptr)
            return false;
        if (contains(resource))
            return true;
        if (count_ == Capacity)
        {
            overflow_ = true;
            return false;
        }
        keys_[count_] = resource;
        holders_[count_] = resource;
        ++count_;
        return true;
    }

    bool contains(Key resource) const noexcept
    {
        for (std::size_t index = 0; index < count_; ++index)
        {
            if (keys_[index] == resource)
                return true;
        }
        return false;
    }

    void clear() noexcept
    {
        for (std::size_t index = 0; index < count_; ++index)
        {
            keys_[index] = nullptr;
            holders_[index] = Holder{};
        }
        count_ = 0;
        overflow_ = false;
    }

    std::size_t count() const noexcept { return count_; }
    bool overflowed() const noexcept { return overflow_; }

private:
    std::array<Key, Capacity> keys_ = {};
    std::array<Holder, Capacity> holders_ = {};
    std::size_t count_ = 0;
    bool overflow_ = false;
};

} // namespace twinmeleon
