#pragma once
#include <d3d12.h>
#include <atomic>
#include <memory>

namespace twinmeleon::d3d12_resource_lifetime {
struct state { std::atomic<bool> retired{false}; };

// No reference to the observed resource: its native lifetime stays unchanged.
// The NGX observer already pins the add-on for the process lifetime, so a
// resource may release this private interface after the replay registry retires.
class marker final : public IUnknown {
    std::atomic<ULONG> references{1};
    std::shared_ptr<state> value;
    ~marker() { value->retired.store(true,std::memory_order_release); }
public:
    explicit marker(std::shared_ptr<state> lifetime):value(std::move(lifetime)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void **output) override {
        if(!output)return E_POINTER;
        *output=nullptr;
        if(id!=__uuidof(IUnknown))return E_NOINTERFACE;
        *output=static_cast<IUnknown*>(this);AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return references.fetch_add(1,std::memory_order_relaxed)+1; }
    ULONG STDMETHODCALLTYPE Release() override {
        const auto count=references.fetch_sub(1,std::memory_order_acq_rel)-1;
        if(!count)delete this;
        return count;
    }
};
inline HRESULT attach(ID3D12Resource *resource,const std::shared_ptr<state> &value) {
    static constexpr GUID key{0x6b13a415,0x00b4,0x45d2,{0xb2,0x8a,0xb1,0xf8,0x76,0x06,0xf4,0xd0}};
    auto *observer=new marker(value);
    const auto result=resource->SetPrivateDataInterface(key,observer);
    observer->Release();
    return result;
}
}
