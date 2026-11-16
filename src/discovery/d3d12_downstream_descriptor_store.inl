// Included after View. Descriptor producers never acquire the replay State lock.
struct DescriptorStore {
    using Versions=descriptor_versions::Catalog<std::shared_ptr<View>,replay_mutex>;
    std::shared_mutex gate;
    Versions versions;
    descriptor_addresses::Directory aliases;
    struct Lifetimes { replay_mutex mutex;std::unordered_map<ID3D12Resource*,std::shared_ptr<ResourceLifetime>> values; };
    std::array<Lifetimes,64> lifetimes;
    replay_mutex pools_mutex;
    std::map<std::pair<DWORD,ID3D12Device*>,std::shared_ptr<descriptor_mirrors::Pool>> pools;
    std::atomic<UINT64> generation{1};

    SIZE_T canonical(SIZE_T address){return aliases.cpu(address);}
    UINT64 native_gpu(UINT64 address){return aliases.gpu(address);}
    void alias(descriptor_addresses::Directory::Alias value){aliases.set(value);}
    std::shared_ptr<View> get(SIZE_T address){return versions.get(canonical(address));}
    void set(SIZE_T address,std::shared_ptr<View> value){versions.set(canonical(address),std::move(value));}
    std::shared_ptr<ResourceLifetime> lifetime(ID3D12Resource* input) {
        if(!input)return {};
        auto& shard=lifetimes[(reinterpret_cast<std::uintptr_t>(input)>>6)%lifetimes.size()];
        std::scoped_lock lock(shard.mutex);auto& entry=shard.values[input];
        if(!entry || entry->retired.load(std::memory_order_acquire)) {
            entry=std::make_shared<ResourceLifetime>();
            Check(d3d12_resource_lifetime::attach(input,entry),"Downstream native resource lifetime attachment");
        }
        return entry;
    }
    void forget(ID3D12Resource* input) {
        auto& shard=lifetimes[(reinterpret_cast<std::uintptr_t>(input)>>6)%lifetimes.size()];
        std::scoped_lock lock(shard.mutex);const auto found=shard.values.find(input);
        if(found!=shard.values.end()){found->second->retired.store(true,std::memory_order_release);shard.values.erase(found);}
    }
    std::shared_ptr<descriptor_mirrors::Pool> pool(ID3D12Device* device) {
        struct Cache { DescriptorStore* owner=nullptr;UINT64 generation=0;ID3D12Device* device=nullptr;std::weak_ptr<descriptor_mirrors::Pool> pool; };
        static thread_local Cache cache;
        const auto current=generation.load(std::memory_order_relaxed);
        if(cache.owner==this && cache.generation==current && cache.device==device)
            if(auto value=cache.pool.lock())return value;
        std::scoped_lock lock(pools_mutex);auto& value=pools[{GetCurrentThreadId(),device}];
        if(!value)value=std::make_shared<descriptor_mirrors::Pool>();
        cache={this,current,device,value};return value;
    }
    void clear() {
        std::unique_lock pause(gate);
        versions.clear();
        for(auto& shard:lifetimes){std::scoped_lock lock(shard.mutex);shard.values.clear();}
        {std::scoped_lock lock(pools_mutex);pools.clear();}
        aliases.clear();
        generation.fetch_add(1,std::memory_order_relaxed);
    }
};
