#pragma once
#include <cstddef>
#include <vector>

namespace twinmeleon
{
// Linear probing with backward-shift deletion: no tombstones. The owner holds
// its descriptor mutex. Entries contain metadata only, never GPU ownership.
template<class Entry>
class descriptor_index_table
{
    std::vector<Entry> slots_;
public:
    explicit descriptor_index_table(std::size_t capacity = 65536) : slots_(capacity) {}
    static std::size_t hash(std::size_t key) noexcept {
        key ^= key >> 33;
        key *= static_cast<std::size_t>(0xff51afd7ed558ccdULL);
        key ^= key >> 33;
        return key;
    }
    std::size_t size() const noexcept { return slots_.size(); }
    Entry &operator[](std::size_t i) noexcept { return slots_[i]; }
    const Entry &operator[](std::size_t i) const noexcept { return slots_[i]; }
    auto begin() const noexcept { return slots_.begin(); }
    auto end() const noexcept { return slots_.end(); }
    void erase(std::size_t hole) noexcept {
        const auto mask = size() - 1;
        auto next = (hole + 1) & mask;
        while (slots_[next].state != 0) {
            const auto home = hash(slots_[next].cpu_handle) & mask;
            if (((hole - home) & mask) < ((next - home) & mask)) {
                slots_[hole] = slots_[next];
                hole = next;
            }
            next = (next + 1) & mask;
        }
        slots_[hole] = {};
    }
    void grow() {
        std::vector<Entry> replacement(size() * 2);
        const auto mask = replacement.size() - 1;
        for (const auto &entry : slots_) {
            if (entry.state == 0) continue;
            auto at = hash(entry.cpu_handle) & mask;
            while (replacement[at].state != 0) at = (at + 1) & mask;
            replacement[at] = entry;
        }
        slots_.swap(replacement);
    }
};
}
