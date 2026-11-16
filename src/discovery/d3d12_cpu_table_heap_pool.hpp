#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

namespace twinmeleon::cpu_table_heaps {
// A table's snapshots own its lease. Reuse starts only after the last snapshot
// releases it; returning a heap never scans or allocates a retirement array.
class Pool : public std::enable_shared_from_this<Pool> {
    using Heap=Microsoft::WRL::ComPtr<ID3D12DescriptorHeap>;
    struct Bucket {std::vector<Heap> free;std::size_t created=0;};
    Microsoft::WRL::ComPtr<ID3D12Device> device_;
    std::mutex mutex_;
    std::map<UINT,Bucket> buckets_;
    void release(UINT count,Heap heap) {
        std::scoped_lock lock(mutex_);
        buckets_.find(count)->second.free.push_back(std::move(heap));
    }
public:
    explicit Pool(ID3D12Device* device):device_(device){}
    struct Lease {
        std::shared_ptr<Pool> owner;
        Heap heap;
        UINT count;
        Lease(std::shared_ptr<Pool> pool,Heap value,UINT size)
            :owner(std::move(pool)),heap(std::move(value)),count(size){}
        ~Lease(){owner->release(count,std::move(heap));}
    };
    ID3D12Device* device()const noexcept{return device_.Get();}
    template<class Check> std::shared_ptr<Lease> acquire(UINT count,Check check) {
        std::scoped_lock lock(mutex_);
        auto& bucket=buckets_[count];Heap heap;
        if(!bucket.free.empty()){heap=std::move(bucket.free.back());bucket.free.pop_back();}
        else {
            // Reserve before publication so the last-owner release cannot grow
            // the free list while destroying a recorded/GPU-retained snapshot.
            bucket.free.reserve(bucket.created+1);
            D3D12_DESCRIPTOR_HEAP_DESC shape{};
            shape.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;shape.NumDescriptors=count;
            check(device_->CreateDescriptorHeap(&shape,IID_PPV_ARGS(&heap)),"Downstream cached CPU table");
            heap->SetName(L"Twmn.G3.CachedCpuTable");++bucket.created;
        }
        return std::make_shared<Lease>(shared_from_this(),std::move(heap),count);
    }
};
}
