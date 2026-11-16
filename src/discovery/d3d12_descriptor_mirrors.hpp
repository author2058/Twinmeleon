#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <memory>
#include <mutex>
#include <vector>
#include <atomic>

namespace twinmeleon::descriptor_mirrors {
struct Heap {
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> value;
    UINT increment = 0;
    std::atomic<unsigned long long>* live = nullptr;
    ~Heap(){if(live)live->fetch_sub(1,std::memory_order_relaxed);}
};
struct Location {
    std::shared_ptr<Heap> heap;
    UINT index = 0;
    D3D12_CPU_DESCRIPTOR_HANDLE cpu()const {
        return {heap->value->GetCPUDescriptorHandleForHeapStart().ptr+SIZE_T(index)*heap->increment};
    }
};
// Each producing thread owns its allocation stream. GPU snapshot releases can
// return slots from other threads, so the free list has independent protection.
class Pool : public std::enable_shared_from_this<Pool> {
    std::mutex mutex_;
    std::vector<Location> free_;
    std::shared_ptr<Heap> current_;
    UINT used_ = 0;
    D3D12_DESCRIPTOR_HEAP_TYPE type_;
    std::atomic<unsigned long long> *created_,*live_;
public:
    explicit Pool(D3D12_DESCRIPTOR_HEAP_TYPE type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
        std::atomic<unsigned long long>* created=nullptr,std::atomic<unsigned long long>* live=nullptr)
        :type_(type),created_(created),live_(live){}
    struct Slot : Location {
        std::shared_ptr<Pool> owner;
        ~Slot(){owner->release({heap,index});}
    };
    void release(Location value) {
        std::scoped_lock lock(mutex_);free_.push_back(std::move(value));
    }
    template<class Check> std::shared_ptr<Slot> allocate(ID3D12Device* device,Check check) {
        Location location;
        {
            std::scoped_lock lock(mutex_);
            if(!free_.empty()){location=std::move(free_.back());free_.pop_back();}
            else if(current_ && used_<1024)location={current_,used_++};
        }
        if(!location.heap) {
            auto heap=std::make_shared<Heap>();
            D3D12_DESCRIPTOR_HEAP_DESC desc{};desc.Type=type_;desc.NumDescriptors=1024;
            check(device->CreateDescriptorHeap(&desc,IID_PPV_ARGS(&heap->value)),"Immutable CPU view descriptors");
            if(created_)created_->fetch_add(1,std::memory_order_relaxed);
            if(live_){live_->fetch_add(1,std::memory_order_relaxed);heap->live=live_;}
            heap->increment=device->GetDescriptorHandleIncrementSize(desc.Type);
            std::scoped_lock lock(mutex_);free_.reserve(free_.capacity()+1024);
            current_=std::move(heap);used_=1;location={current_,0};
        }
        auto slot=std::make_shared<Slot>();
        static_cast<Location&>(*slot)=std::move(location);slot->owner=shared_from_this();return slot;
    }
};
}
