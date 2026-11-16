#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace twinmeleon::descriptor_versions {
// Authoritative CPU descriptor versions. Producers publish synchronously;
// consumers pull changes without registering callbacks on the producer path.
// Pages partition addresses, not descriptor capacity or application resources.
template<class Value, class Mutex = std::mutex> class Catalog {
    static constexpr std::uintptr_t page_bytes = 4096;
    struct Entry {
        Value value{};
        std::uint64_t revision = 0;
        std::uintptr_t address = 0;
        Entry* older = nullptr;
        Entry* newer = nullptr;
    };
    struct Page {
        Mutex mutex;
        std::unordered_map<std::uintptr_t, Entry> entries;
        std::array<Entry*,128> slots{};
        // unordered_map keeps Entry addresses stable across rehash. Move the
        // existing node to the newest end instead of ordering a tree per write.
        Entry* newest = nullptr;
        std::atomic<std::uint64_t> revision{0};
    };
    struct Shard { Mutex mutex; std::unordered_map<std::uintptr_t,std::shared_ptr<Page>> pages; };
    std::array<Shard,64> shards_;
    inline static std::atomic<std::uint64_t> next_generation_{0};
    std::atomic<std::uint64_t> generation_{++next_generation_};
    std::atomic<std::size_t> size_{0};
    std::shared_ptr<Page> page_owner(std::uintptr_t number) {
        auto& shard = shards_[number % shards_.size()];
        std::scoped_lock lock(shard.mutex);
        auto& result = shard.pages[number];
        if(!result)result = std::make_shared<Page>();
        return result;
    }
    Page* page(std::uintptr_t number) {
        struct Cache { const Catalog* owner = nullptr; std::uint64_t generation = 0;
            std::uintptr_t number = 0; Page* value = nullptr; };
        static thread_local std::array<Cache,128> cache;
        // Heap starts commonly share low alignment bits. Mix the page number
        // so different heaps do not all evict the same direct-mapped entry.
        auto& cached = cache[(number ^ (number>>7) ^ (number>>17)) % cache.size()];
        const auto generation = generation_.load(std::memory_order_acquire);
        if(cached.owner == this && cached.generation == generation && cached.number == number)
            return cached.value;
        auto value=page_owner(number);
        // The catalog owns every page until clear; the owner excludes all
        // producers/consumers during clear. The generation rejects stale TLS
        // pointers afterwards without keeping retired views alive in TLS.
        cached = {this,generation,number,value.get()};
        return value.get();
    }
    // The page lock covers this index; map nodes survive rehash and range clear.
    Entry* lookup(Page& target,std::uintptr_t address,bool create) {
        const auto offset=address%page_bytes;
        auto& cached=target.slots[(offset^(offset>>7))%target.slots.size()];
        if(cached && cached->address==address)return cached;
        if(create) {
            auto [found,inserted]=target.entries.try_emplace(address);
            if(inserted){found->second.address=address;size_.fetch_add(1,std::memory_order_relaxed);}
            cached=&found->second;
        }else {
            const auto found=target.entries.find(address);
            if(found==target.entries.end())return nullptr;
            cached=&found->second;
        }
        return cached;
    }
    Value replace(Page& target, std::uintptr_t address, Value& value) {
        auto& entry=*lookup(target,address,true);
        if(entry.value == value)return {};
        Value retired = std::move(entry.value);
        entry.value = std::move(value);
        const auto revision = target.revision.load(std::memory_order_relaxed)+1;
        if(entry.older)entry.older->newer=entry.newer;
        if(entry.newer)entry.newer->older=entry.older;
        else if(entry.revision)target.newest=entry.older;
        entry.older=target.newest;
        entry.newer=nullptr;
        if(target.newest)target.newest->newer=&entry;
        target.newest=&entry;
        entry.revision = revision;
        target.revision.store(revision,std::memory_order_release);
        return retired;
    }
public:
    struct CopyResult {
        bool source_missing=false;
        std::uintptr_t source=0,destination=0;
    };
    struct CopyAddress { std::uintptr_t source=0,destination=0; };
    struct CopyScratch { std::vector<CopyAddress> addresses;std::vector<Value> sources,retired; };
    struct Watch {
        std::uintptr_t first = 0;
        std::uint32_t count = 0, stride = 0;
        struct Cursor { std::shared_ptr<Page> page; std::uint64_t revision = 0; };
        std::vector<Cursor> pages;
    };
    Value get(std::uintptr_t address) {
        auto value = page(address/page_bytes);
        std::scoped_lock lock(value->mutex);
        const auto found = lookup(*value,address,false);
        return found ? found->value : Value{};
    }
    void set(std::uintptr_t address, Value value) {
        auto target = page(address/page_bytes);
        Value retired;
        {
            std::scoped_lock lock(target->mutex);
            retired=replace(*target,address,value);
        }
        // Destructors may release mirrors; never run them under the page lock.
    }
    // Caller reuses retirement storage and excludes reentrant copies while it is
    // in use. Its capacity holds no live versions after this call returns.
    template<class Next> CopyResult copy_batch(Next next,std::uint32_t stride,CopyScratch& scratch) {
        scratch.addresses.clear();scratch.sources.clear();scratch.retired.clear();
        struct Release { CopyScratch& values;~Release(){values.addresses.clear();values.sources.clear();values.retired.clear();} } release{scratch};
        CopyResult result;
        CopyAddress pending;
        bool more=next(pending);
        if(!more)return result;
        // One page's worth of native descriptors bounds scratch, not accepted
        // input: longer and repeated-address requests continue in later chunks.
        const auto limit=std::max<std::size_t>(1,page_bytes/std::max<std::uint32_t>(1,stride));
        scratch.addresses.reserve(limit);
        while(more) {
            const auto destination_number=pending.destination/page_bytes;
            bool aliases=false,all_alias=true;
            do {
                scratch.addresses.push_back(pending);
                const bool alias=pending.source/page_bytes==destination_number;
                aliases=aliases||alias;all_alias=all_alias&&alias;
                more=next(pending);
            }while(more && pending.destination/page_bytes==destination_number && scratch.addresses.size()<limit);
            const auto count=scratch.addresses.size();
            scratch.retired.reserve(count);
            auto* to=page(destination_number);
            const auto read=[&](Page& from,const CopyAddress& address) {
                const auto found=lookup(from,address.source,false);
                Value value=found?found->value:Value{};
                if(!value && !result.source_missing)result={true,address.source,address.destination};
                return value;
            };
            const auto write=[&](const CopyAddress& address,Value& value) {
                auto previous=replace(*to,address.destination,value);
                if(previous)scratch.retired.push_back(std::move(previous));
            };
            if(all_alias) {
                std::scoped_lock lock(to->mutex);
                for(const auto& address:scratch.addresses) {auto value=read(*to,address);write(address,value);}
            }else if(aliases) {
                // Preserve earlier writes that a later source in this same API
                // may reference, without simultaneously owning different pages.
                for(const auto& address:scratch.addresses) {
                    auto value=get(address.source);
                    if(!value && !result.source_missing)result={true,address.source,address.destination};
                    set(address.destination,std::move(value));
                }
            }else {
                scratch.sources.reserve(count);
                std::size_t first=0;
                while(first<count) {
                    const auto number=scratch.addresses[first].source/page_bytes;
                    auto last=first+1;
                    while(last<count && scratch.addresses[last].source/page_bytes==number)++last;
                    auto* from=page(number);
                    {std::scoped_lock lock(from->mutex);for(auto i=first;i<last;++i)scratch.sources.push_back(read(*from,scratch.addresses[i]));}
                    first=last;
                }
                {std::scoped_lock lock(to->mutex);for(std::size_t i=0;i<count;++i)write(scratch.addresses[i],scratch.sources[i]);}
            }
            scratch.addresses.clear();scratch.sources.clear();scratch.retired.clear();
        }
        return result;
    }
    CopyResult copy_range(std::uintptr_t destination,std::uintptr_t source,
        std::uint32_t count,std::uint32_t stride,CopyScratch& scratch) {
        if(count==1) {
            scratch.addresses.clear();scratch.sources.clear();scratch.retired.clear();
            auto value=get(source);
            CopyResult result;if(!value)result={true,source,destination};
            set(destination,std::move(value));return result;
        }
        std::uint32_t index=0;
        return copy_batch([&](CopyAddress& address) {
            if(index==count)return false;
            address={source+std::uintptr_t(index)*stride,destination+std::uintptr_t(index)*stride};
            ++index;return true;
        },stride,scratch);
    }
    Watch watch(std::uintptr_t first, std::uint32_t count, std::uint32_t stride) {
        Watch result{first,count,stride,{}};
        if(!count || !stride)return result;
        const auto last = first+std::uintptr_t(count-1)*stride;
        for(auto number=first/page_bytes;number<=last/page_bytes;++number) {
            auto value = page_owner(number);
            const auto revision = value->revision.load(std::memory_order_acquire);
            result.pages.push_back({std::move(value),revision});
        }
        return result;
    }
    // Receiver only collects immutable values. Driver/cache work runs after poll.
    template<class Receiver> void poll(Watch& watch,Receiver receive) {
        for(auto& cursor:watch.pages) {
            auto& value = *cursor.page;
            if(value.revision.load(std::memory_order_acquire)==cursor.revision)continue;
            std::scoped_lock lock(value.mutex);
            for(auto* entry=value.newest;entry && entry->revision>cursor.revision;entry=entry->older) {
                const auto address=entry->address;
                if(address<watch.first)continue;
                const auto offset=address-watch.first;
                if(offset%watch.stride || offset/watch.stride>=watch.count)continue;
                receive(static_cast<std::uint32_t>(offset/watch.stride),entry->value);
            }
            cursor.revision=value.revision.load(std::memory_order_relaxed);
        }
    }
    std::size_t size()const noexcept{return size_.load(std::memory_order_relaxed);}
    // A newly created native heap may reuse CPU addresses from a destroyed one.
    // Its uninitialized slots must not inherit the previous heap's versions.
    void clear_range(std::uintptr_t first,std::uintptr_t bytes) {
        if(!bytes)return;
        std::vector<std::uintptr_t> addresses;
        for(auto number=first/page_bytes;number<=(first+bytes-1)/page_bytes;++number) {
            auto& shard=shards_[number%shards_.size()];std::shared_ptr<Page> value;
            {std::scoped_lock lock(shard.mutex);const auto found=shard.pages.find(number);if(found!=shard.pages.end())value=found->second;}
            if(!value)continue;
            std::scoped_lock lock(value->mutex);
            for(const auto& [address,entry]:value->entries)
                if(address>=first && address-first<bytes && entry.value)addresses.push_back(address);
        }
        for(auto address:addresses)set(address,{});
    }
    // A one-time consumer handoff. The owner excludes producers for the whole
    // visit; callbacks must not enter this catalog or retain raw Entry pointers.
    template<class Receiver> void visit(Receiver receive) {
        for(auto& shard:shards_) {
            std::scoped_lock lock(shard.mutex);
            for(auto& [number,page]:shard.pages) {
                std::scoped_lock page_lock(page->mutex);
                for(const auto& [address,entry]:page->entries)receive(address,entry.value);
            }
        }
    }
    // The owner retires consumers and excludes producers before clearing.
    void clear() {
        for(auto& shard:shards_) { std::scoped_lock lock(shard.mutex);shard.pages.clear(); }
        size_.store(0,std::memory_order_relaxed);
        generation_.store(++next_generation_,std::memory_order_release);
    }
};
}
