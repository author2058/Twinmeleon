#pragma once
#include <dxgi1_4.h>
#include <d3d12.h>
#include <wrl/client.h>
#include <MinHook.h>
#include <mutex>
#include <set>
#include <map>
#include <algorithm>
#include <string>
#include "source_fg_observation.hpp"
#include "../../../src/discovery/d3d12_downstream_replay.hpp"

namespace twmn_source_presentation {
using Report=void(*)(const char*,const std::string&);
using Upgrade=unsigned(__cdecl*)(void**);
using Native=unsigned(__cdecl*)(void*,void**);
using FactoryCreate=HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory2*,IUnknown*,HWND,const DXGI_SWAP_CHAIN_DESC1*,const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*,IDXGIOutput*,IDXGISwapChain1**);
using Present=HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*,UINT,UINT);
using Present1=HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*,UINT,UINT,const DXGI_PRESENT_PARAMETERS*);
using Release=ULONG(STDMETHODCALLTYPE*)(IDXGISwapChain*);
inline Report report=nullptr;
inline Upgrade original_upgrade=nullptr;
inline Native original_native=nullptr;
inline FactoryCreate original_factory_create=nullptr;
inline bool factory_observed=false;
inline Present original_present=nullptr;
inline Present1 original_present1=nullptr;
inline Release original_release=nullptr;
using Frame=void(*)(HWND,ID3D12CommandQueue*,ID3D12Resource*,std::uint64_t);
inline Frame before_present=nullptr;
inline std::atomic<HWND> logical_window=nullptr;
struct Chain {std::uint64_t presents=0;DWORD first_thread=0;HWND window=nullptr;Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;};
inline std::map<void*,Chain> chains;
inline std::recursive_mutex mutex;
inline std::set<void*> observed;
inline thread_local void* presenting=nullptr;
struct PresentScope {
    void* previous=presenting;
    explicit PresentScope(void* chain){presenting=chain;}
    ~PresentScope(){presenting=previous;}
};
inline void Presented(IDXGISwapChain* chain,UINT flags) {
    if((flags&DXGI_PRESENT_TEST) || !twmn_source_fg::NativePresentation())return;
    Chain state;
    {std::scoped_lock lock(mutex);const auto found=chains.find(chain);if(found==chains.end())return;
        auto& entry=found->second;++entry.presents;if(!entry.first_thread)entry.first_thread=GetCurrentThreadId();state=entry;}
    Microsoft::WRL::ComPtr<IDXGISwapChain3> modern;Microsoft::WRL::ComPtr<ID3D12Resource> buffer;
    if(SUCCEEDED(chain->QueryInterface(IID_PPV_ARGS(&modern))))modern->GetBuffer(modern->GetCurrentBackBufferIndex(),IID_PPV_ARGS(&buffer));
    if(state.presents==1 && report)report("source_presentation_input",",\"swapchain\":"+std::to_string(reinterpret_cast<uintptr_t>(chain))+
        ",\"present_thread\":"+std::to_string(state.first_thread)+",\"backbuffer\":"+std::to_string(reinterpret_cast<uintptr_t>(buffer.Get())));
    if(twmn_source_fg::NativeActive() && before_present && state.queue && buffer) {
        before_present(state.window,state.queue.Get(),buffer.Get(),state.presents);
    }
}
inline bool OwnsScene(HWND window){return twmn_source_fg::NativePresentation() && window==logical_window.load(std::memory_order_acquire);}
inline HRESULT STDMETHODCALLTYPE PresentFrame(IDXGISwapChain* chain,UINT interval,UINT flags) {
    PresentScope scope(chain);const auto error=GetLastError();
    if(scope.previous!=chain)Presented(chain,flags);
    const twinmeleon::downstream_replay::native_presentation_scope native_presentation;
    SetLastError(error);return original_present(chain,interval,flags);
}
inline HRESULT STDMETHODCALLTYPE PresentFrame1(IDXGISwapChain1* chain,UINT interval,UINT flags,const DXGI_PRESENT_PARAMETERS* params) {
    PresentScope scope(chain);const auto error=GetLastError();
    if(scope.previous!=chain)Presented(chain,flags);
    const twinmeleon::downstream_replay::native_presentation_scope native_presentation;
    SetLastError(error);return original_present1(chain,interval,flags,params);
}
inline ULONG STDMETHODCALLTYPE ReleaseChain(IDXGISwapChain* chain) {
    const auto references=original_release(chain);const auto error=GetLastError();
    if(!references){std::scoped_lock lock(mutex);observed.erase(chain);chains.erase(chain);
        const auto next=std::find_if(chains.begin(),chains.end(),[](const auto& entry){return entry.second.queue!=nullptr;});
        logical_window.store(next==chains.end()?nullptr:next->second.window,std::memory_order_release);}
    SetLastError(error);return references;
}
inline void Observe(void* object,const char* operation) {
    if(!object)return;
    Microsoft::WRL::ComPtr<IDXGISwapChain> chain;
    if(FAILED(static_cast<IUnknown*>(object)->QueryInterface(IID_PPV_ARGS(&chain))))return;
    std::scoped_lock lock(mutex);
    if(!observed.insert(chain.Get()).second)return;
    DXGI_SWAP_CHAIN_DESC desc{};const auto result=chain->GetDesc(&desc);
    const auto table=*reinterpret_cast<void***>(chain.Get());
    if(report)report("source_presentation_interface",",\"operation\":\""+std::string(operation)+
        "\",\"swapchain\":"+std::to_string(reinterpret_cast<uintptr_t>(chain.Get()))+
        ",\"window\":"+std::to_string(reinterpret_cast<uintptr_t>(desc.OutputWindow))+
        ",\"description_result\":"+std::to_string(static_cast<unsigned>(result))+
        ",\"present_entry\":"+std::to_string(reinterpret_cast<uintptr_t>(table[8])));
    auto& state=chains[chain.Get()];state.window=desc.OutputWindow;
    const auto hook=[&](void* object,unsigned slot,void* replacement,void** original) {
        if(*original)return;
        const auto methods=*reinterpret_cast<void***>(object);
        const auto created=MH_CreateHook(methods[slot],replacement,original);
        const auto enabled=created==MH_OK?MH_EnableHook(methods[slot]):created;
        if(report)report("source_presentation_observer",",\"api\":\"application Present\",\"slot\":"+std::to_string(slot)+",\"hook_status\":"+std::to_string(enabled));
    };
    hook(chain.Get(),8,reinterpret_cast<void*>(&PresentFrame),reinterpret_cast<void**>(&original_present));
    hook(chain.Get(),2,reinterpret_cast<void*>(&ReleaseChain),reinterpret_cast<void**>(&original_release));
    Microsoft::WRL::ComPtr<IDXGISwapChain1> newer;
    if(SUCCEEDED(chain->QueryInterface(IID_PPV_ARGS(&newer))))hook(newer.Get(),22,reinterpret_cast<void*>(&PresentFrame1),reinterpret_cast<void**>(&original_present1));
}
inline unsigned __cdecl UpgradeInterface(void** object) {
    const auto result=original_upgrade(object);const auto error=GetLastError();
    if(!result && object)Observe(*object,"slUpgradeInterface");
    SetLastError(error);return result;
}
inline unsigned __cdecl GetNativeInterface(void* object,void** native) {
    const auto result=original_native(object,native);const auto error=GetLastError();
    if(!result){Observe(object,"slGetNativeInterface proxy");if(native)Observe(*native,"slGetNativeInterface native");}
    SetLastError(error);return result;
}
inline HRESULT STDMETHODCALLTYPE CreateSwapChainForHwnd(IDXGIFactory2* factory,IUnknown* device,HWND window,
    const DXGI_SWAP_CHAIN_DESC1* desc,const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreen,IDXGIOutput* restrict_to,IDXGISwapChain1** output) {
    const auto result=original_factory_create(factory,device,window,desc,fullscreen,restrict_to,output);
    const auto error=GetLastError();
    if(SUCCEEDED(result) && output) {
        Observe(*output,"application CreateSwapChainForHwnd");
        std::scoped_lock lock(mutex);auto& state=chains[*output];state.window=window;
        if(SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&state.queue))))logical_window.store(window,std::memory_order_release);
    }
    SetLastError(error);return result;
}
inline void ObserveModule(HMODULE module,FARPROC(WINAPI* resolve)(HMODULE,LPCSTR),Report output) {
    report=output;std::scoped_lock lock(mutex);
    const auto install=[&](const char* name,void* replacement,void** original) {
        if(*original)return;
        const auto target=resolve(module,name);if(!target)return;
        const auto created=MH_CreateHook(reinterpret_cast<void*>(target),replacement,original);
        const auto enabled=created==MH_OK?MH_QueueEnableHook(reinterpret_cast<void*>(target)):created;
        if(report)report("source_presentation_observer",",\"api\":\""+std::string(name)+"\",\"hook_status\":"+std::to_string(enabled));
    };
    install("slUpgradeInterface",reinterpret_cast<void*>(&UpgradeInterface),reinterpret_cast<void**>(&original_upgrade));
    install("slGetNativeInterface",reinterpret_cast<void*>(&GetNativeInterface),reinterpret_cast<void**>(&original_native));
    if(!factory_observed && original_upgrade)if(const auto create=resolve(module,"CreateDXGIFactory1")) {
        factory_observed=true;
        Microsoft::WRL::ComPtr<IDXGIFactory2> factory;
        const auto result=reinterpret_cast<HRESULT(WINAPI*)(REFIID,void**)>(create)(IID_PPV_ARGS(&factory));
        if(SUCCEEDED(result)) {
            const auto table=*reinterpret_cast<void***>(factory.Get());
            const auto created=MH_CreateHook(table[15],reinterpret_cast<void*>(&CreateSwapChainForHwnd),reinterpret_cast<void**>(&original_factory_create));
            const auto enabled=created==MH_OK?MH_QueueEnableHook(table[15]):created;
            if(report)report("source_presentation_observer",",\"api\":\"IDXGIFactory2::CreateSwapChainForHwnd\",\"hook_status\":"+std::to_string(enabled));
        } else if(report)report("source_presentation_observer",",\"api\":\"CreateDXGIFactory1\",\"result\":"+std::to_string(static_cast<unsigned>(result)));
    }
}
}
