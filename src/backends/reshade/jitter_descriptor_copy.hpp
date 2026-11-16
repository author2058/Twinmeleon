#pragma once
#include <reshade_api.hpp>
#include <cstdint>
#include <map>
#include <set>
#include <vector>

namespace twinmeleon::detail
{
using jitter_descriptor_key = std::pair<std::uint64_t, std::uint32_t>;
using jitter_descriptor_map = std::map<jitter_descriptor_key, reshade::api::buffer_range>;

// The cache contains CBVs only. Copying an absent source must still remove any
// old destination CBV. Snapshot first so overlapping ranges have copy semantics.
template<class Assign, class Erase>
inline void copy_jitter_descriptors_impl(const jitter_descriptor_map &descriptors,
    jitter_descriptor_key source, jitter_descriptor_key destination, std::uint32_t count,
    Assign assign, Erase erase)
{
    if (!count || source == destination) return;
    if (count == 1)
    {
        const auto found = descriptors.find(source);
        if (found != descriptors.end() && found->second.buffer.handle)
        {
            const auto value = found->second;
            assign(destination, value);
        }
        else if (const auto old = descriptors.find(destination); old != descriptors.end()) erase(old);
        return;
    }
    const auto source_end = static_cast<std::uint64_t>(source.second) + count;
    const auto destination_end = static_cast<std::uint64_t>(destination.second) + count;
    std::vector<std::pair<std::uint32_t, reshade::api::buffer_range>> values;
    for (auto it = descriptors.lower_bound(source);
         it != descriptors.end() && it->first.first == source.first && it->first.second < source_end; ++it)
        if (it->second.buffer.handle)
            values.emplace_back(it->first.second - source.second, it->second);

    auto source_value = values.cbegin();
    for (auto it = descriptors.lower_bound(destination);
         it != descriptors.end() && it->first.first == destination.first && it->first.second < destination_end;)
    {
        const auto offset = it->first.second - destination.second;
        while (source_value != values.cend() && source_value->first < offset) ++source_value;
        // Keep existing nodes for CBV-to-CBV updates; erase only holes.
        if (source_value != values.cend() && source_value->first == offset) ++it;
        else it = erase(it);
    }
    for (const auto &[offset, value] : values)
        assign({destination.first, destination.second + offset}, value);
}

inline void copy_jitter_descriptors(jitter_descriptor_map &descriptors,
    jitter_descriptor_key source, jitter_descriptor_key destination, std::uint32_t count)
{
    copy_jitter_descriptors_impl(descriptors, source, destination, count,
        [&](jitter_descriptor_key key, const reshade::api::buffer_range &value) { descriptors[key] = value; },
        [&](jitter_descriptor_map::const_iterator it) { return descriptors.erase(it); });
}

// Resource destruction visits only descriptors that reference that resource.
// All writes own both indexes, including overlapping copies and overwritten holes.
class jitter_descriptor_cache
{
public:
    const jitter_descriptor_map &values() const { return descriptors_; }

    void update(jitter_descriptor_key key, const reshade::api::buffer_range &value)
    {
        const auto old = descriptors_.find(key);
        if (old != descriptors_.end())
        {
            if (old->second.buffer == value.buffer) { old->second = value; return; }
            unindex(key, old->second.buffer.handle);
        }
        if (!value.buffer.handle)
        {
            if (old != descriptors_.end()) descriptors_.erase(old);
            return;
        }
        descriptors_.insert_or_assign(key, value);
        resources_[value.buffer.handle].insert(key);
    }

    void erase(jitter_descriptor_key key)
    {
        const auto it = descriptors_.find(key);
        if (it != descriptors_.end()) erase_entry(it);
    }

    void erase_range(jitter_descriptor_key first, std::uint32_t count)
    {
        const auto end = static_cast<std::uint64_t>(first.second) + count;
        for (auto it = descriptors_.lower_bound(first);
             it != descriptors_.end() && it->first.first == first.first && it->first.second < end;)
            it = erase_entry(it);
    }

    std::size_t destroy_resource(reshade::api::resource resource)
    {
        const auto it = resources_.find(resource.handle);
        if (it == resources_.end()) return 0;
        const auto count = it->second.size();
        for (const auto &key : it->second) descriptors_.erase(key);
        resources_.erase(it);
        return count;
    }

    void copy(jitter_descriptor_key source, jitter_descriptor_key destination, std::uint32_t count)
    {
        copy_jitter_descriptors_impl(descriptors_, source, destination, count,
            [&](jitter_descriptor_key key, const reshade::api::buffer_range &value) { update(key, value); },
            [&](jitter_descriptor_map::const_iterator it) { return erase_entry(it); });
    }

private:
    void unindex(jitter_descriptor_key key, std::uint64_t resource)
    {
        auto it = resources_.find(resource);
        it->second.erase(key);
        if (it->second.empty()) resources_.erase(it);
    }

    jitter_descriptor_map::iterator erase_entry(jitter_descriptor_map::const_iterator it)
    {
        unindex(it->first, it->second.buffer.handle);
        return descriptors_.erase(it);
    }

    jitter_descriptor_map descriptors_;
    std::map<std::uint64_t, std::set<jitter_descriptor_key>> resources_;
};
}
