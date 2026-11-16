#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <limits>
#include <map>
#include <mutex>
#include <shared_mutex>

namespace twinmeleon::descriptor_addresses {
class Directory {
public:
    struct Alias {
        std::uintptr_t public_start=0,native_start=0,span=0;
        std::uint64_t public_gpu=0,native_gpu=0;
        bool operator==(const Alias&)const=default;
    };
private:
    std::shared_mutex mutex_;
    std::map<std::uintptr_t,Alias> aliases_;
    inline static std::atomic<std::uint64_t> next_revision_{0};
    std::atomic<std::uint64_t> revision_{++next_revision_};
public:
    std::uintptr_t cpu(std::uintptr_t address) {
        struct Range { std::uintptr_t first=1,last=0,native_first=0; };
        struct Cache { std::uint64_t revision=0;unsigned next=0;std::array<Range,8> ranges; };
        static thread_local Cache cache;
        auto revision=revision_.load(std::memory_order_acquire);
        if(cache.revision==revision) {
            for(const auto& range:cache.ranges)
                if(address>=range.first && address<=range.last)return range.native_first+(address-range.first);
        } else cache={revision,0,{}};
        std::shared_lock lock(mutex_);
        revision=revision_.load(std::memory_order_relaxed);
        if(cache.revision!=revision)cache={revision,0,{}};
        const auto next=aliases_.upper_bound(address);
        Range range{0,next==aliases_.end()?std::numeric_limits<std::uintptr_t>::max():next->first-1,0};
        if(next!=aliases_.begin()) {
            const auto& alias=std::prev(next)->second;
            if(address-alias.public_start<alias.span) {
                range.first=alias.public_start;range.native_first=alias.native_start;
                range.last=(std::min)(range.last,alias.public_start+alias.span-1);
            } else range.first=range.native_first=alias.public_start+alias.span;
        }
        cache.ranges[cache.next++%cache.ranges.size()]=range;
        return range.native_first+(address-range.first);
    }
    std::uint64_t gpu(std::uint64_t address) {
        std::shared_lock lock(mutex_);
        for(const auto& [key,alias]:aliases_)
            if(alias.public_gpu && address>=alias.public_gpu && address-alias.public_gpu<alias.span)
                return alias.native_gpu+address-alias.public_gpu;
        return address;
    }
    void set(Alias value) {
        std::unique_lock lock(mutex_);
        auto [found,inserted]=aliases_.try_emplace(value.public_start,value);
        if(!inserted && found->second==value)return;
        found->second=value;
        // Invalidates positive and negative intervals, including on other
        // recording threads. Rebinding an unchanged heap does not invalidate.
        revision_.store(++next_revision_,std::memory_order_release);
    }
    std::size_t size(){std::shared_lock lock(mutex_);return aliases_.size();}
    template<class Receiver> void visit(Receiver receive) {
        std::shared_lock lock(mutex_);receive(aliases_);
    }
    void clear() {
        std::unique_lock lock(mutex_);aliases_.clear();
        revision_.store(++next_revision_,std::memory_order_release);
    }
};
}
