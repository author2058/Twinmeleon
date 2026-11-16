#pragma once
#include "d3d12_descriptor_mirrors.hpp"
#include "d3d12_replay_failure.hpp"
#include <map>
#include <tuple>
#include <array>

namespace twinmeleon::capture_descriptor_pool {
// Weak registry entries never pin devices or heaps. Immutable snapshots own
// their slots, and those slots keep a pool alive across recording/GPU leases.
inline std::mutex mutex;
inline std::map<std::tuple<DWORD,ID3D12Device*,unsigned>,std::weak_ptr<descriptor_mirrors::Pool>> pools;
inline std::shared_ptr<descriptor_mirrors::Pool> get(ID3D12Device* device,D3D12_DESCRIPTOR_HEAP_TYPE type) {
    struct Cache {ID3D12Device* device=nullptr;std::weak_ptr<descriptor_mirrors::Pool> pool;};
    static thread_local std::array<Cache,4> cache;
    auto& local=cache[static_cast<unsigned>(type)];
    if(local.device==device)if(auto pool=local.pool.lock())return pool;
    std::scoped_lock lock(mutex);auto& entry=pools[{GetCurrentThreadId(),device,static_cast<unsigned>(type)}];
    auto pool=entry.lock();
    if(!pool) {
        pool=std::make_shared<descriptor_mirrors::Pool>(type,
            &downstream_replay::failure_context::capture_pool_created[type],
            &downstream_replay::failure_context::capture_pool_live[type]);
        entry=pool;
    }
    local={device,pool};return pool;
}
}
