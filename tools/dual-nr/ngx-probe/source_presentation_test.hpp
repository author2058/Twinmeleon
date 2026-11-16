#pragma once
#include "source_presentation.hpp"
#include "source_frame_clock.hpp"
#include "presentation_frame_metadata_test.hpp"
#include <cassert>

namespace source_presentation_test {
struct Object final:IUnknown {
    ULONG references=1;bool queue=false;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** output)override {
        if(id!=__uuidof(IUnknown) && !(queue && id==__uuidof(ID3D12CommandQueue))){*output=nullptr;return E_NOINTERFACE;}
        *output=this;AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef()override{return ++references;}
    ULONG STDMETHODCALLTYPE Release()override{return --references;}
};
struct Chain {void** methods;ULONG references=1;};
inline Object queue,buffer;
inline Chain* created=nullptr;
inline unsigned frame_calls=0,buffer_queries=0,native_calls=0;
inline HRESULT STDMETHODCALLTYPE Query(void* object,REFIID id,void** output) {
    if(id!=__uuidof(IUnknown) && id!=__uuidof(IDXGISwapChain) && id!=__uuidof(IDXGISwapChain1) && id!=__uuidof(IDXGISwapChain3)){
        *output=nullptr;return E_NOINTERFACE;
    }
    ++static_cast<Chain*>(object)->references;*output=object;SetLastError(456);return S_OK;
}
inline ULONG STDMETHODCALLTYPE AddRef(void* object){return ++static_cast<Chain*>(object)->references;}
inline ULONG STDMETHODCALLTYPE Release(void* object){return --static_cast<Chain*>(object)->references;}
inline HRESULT STDMETHODCALLTYPE Desc(void*,DXGI_SWAP_CHAIN_DESC* value){*value={};value->OutputWindow=reinterpret_cast<HWND>(0x1234);return S_OK;}
inline UINT STDMETHODCALLTYPE Index(void*){return 1;}
inline HRESULT STDMETHODCALLTYPE Buffer(void*,UINT index,REFIID id,void** output) {
    assert(index==1 && id==__uuidof(ID3D12Resource));++buffer_queries;buffer.AddRef();*output=&buffer;SetLastError(789);return S_OK;
}
inline HRESULT STDMETHODCALLTYPE Present(IDXGISwapChain*,UINT interval,UINT flags) {
    assert(twinmeleon::downstream_replay::native_presentation_depth>0);
    assert(interval==2 && flags<=DXGI_PRESENT_TEST && GetLastError()==123);++native_calls;SetLastError(321);return S_FALSE;
}
inline HRESULT STDMETHODCALLTYPE Present1(IDXGISwapChain1* chain,UINT interval,UINT flags,const DXGI_PRESENT_PARAMETERS* params) {
    assert(params==reinterpret_cast<const DXGI_PRESENT_PARAMETERS*>(0x2468));
    return twmn_source_presentation::PresentFrame(chain,interval,flags); // A legal forwarding implementation.
}
inline HRESULT STDMETHODCALLTYPE Create(IDXGIFactory2*,IUnknown*,HWND,const DXGI_SWAP_CHAIN_DESC1*,const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*,IDXGIOutput*,IDXGISwapChain1** output) {
    *output=reinterpret_cast<IDXGISwapChain1*>(created);SetLastError(321);return S_OK;
}
inline void Frame(HWND window,ID3D12CommandQueue* source_queue,ID3D12Resource* source,std::uint64_t frame) {
    assert(twinmeleon::downstream_replay::native_presentation_depth==0);
    assert(window==reinterpret_cast<HWND>(0x1234) && source_queue==reinterpret_cast<ID3D12CommandQueue*>(&queue));
    assert(source==reinterpret_cast<ID3D12Resource*>(&buffer) && frame==frame_calls+1);++frame_calls;SetLastError(999);
}
inline void Run() {
    presentation_frame_metadata_test::Run();
    ngx_host::SourceFrameClock frames;
    for(unsigned i=1;i<=1000;++i)assert(frames.PhysicalFrame(false)==i);
    // Enabling FG starts the wrapper's count at 1 while this stream continues.
    for(unsigned local=1;local<=3;++local) {
        const auto frame=frames.BeginLogicalFrame();assert(frame==1000+local);
        assert(frames.PhysicalFrame(true)==frame && frames.PhysicalFrame(true)==frame);
    }
    assert(frames.PhysicalFrame(false)==1004); // FG disabled without retiring hosts.
    assert(frames.BeginLogicalFrame()==1005);  // FG re-enabled with a new wrapper count.
    assert(frames.PhysicalFrame(true)==1005 && frames.Current()==1005);
    using namespace twmn_source_presentation;
    void* methods[37]{};methods[0]=reinterpret_cast<void*>(&Query);methods[1]=reinterpret_cast<void*>(&AddRef);
    methods[2]=reinterpret_cast<void*>(&Release);methods[9]=reinterpret_cast<void*>(&Buffer);methods[12]=reinterpret_cast<void*>(&Desc);methods[36]=reinterpret_cast<void*>(&Index);
    Chain owned{methods},other{methods};created=&owned;queue.queue=true;
    original_factory_create=&Create;original_present=&Present;original_present1=&Present1;
    original_release=reinterpret_cast<twmn_source_presentation::Release>(&Release);before_present=&Frame;
    IDXGISwapChain1* output=nullptr;
    assert(CreateSwapChainForHwnd(nullptr,&queue,reinterpret_cast<HWND>(0x1234),nullptr,nullptr,nullptr,&output)==S_OK && GetLastError()==321);
    auto& fg=twmn_source_fg::Get();const bool configured=fg.configured.exchange(false);
    auto* chain=reinterpret_cast<IDXGISwapChain*>(&owned);
    SetLastError(123);assert(PresentFrame(chain,2,0)==S_FALSE && GetLastError()==321 && frame_calls==0 && buffer_queries==0);
    fg.native_features=1;
    assert(OwnsScene(reinterpret_cast<HWND>(0x1234))); // Generated physical surfaces are never source inputs.
    SetLastError(123);assert(PresentFrame(chain,2,DXGI_PRESENT_TEST)==S_FALSE && frame_calls==0 && buffer_queries==0);
    SetLastError(123);assert(PresentFrame(reinterpret_cast<IDXGISwapChain*>(&other),2,0)==S_FALSE && frame_calls==0);
    SetLastError(123);assert(PresentFrame(chain,2,0)==S_FALSE && GetLastError()==321 && frame_calls==1 && buffer_queries==1);
    SetLastError(123);assert(PresentFrame1(output,2,0,reinterpret_cast<const DXGI_PRESENT_PARAMETERS*>(0x2468))==S_FALSE && frame_calls==2 && buffer_queries==2);
    fg.configured=true;
    SetLastError(123);assert(PresentFrame(chain,2,0)==S_FALSE && frame_calls==2); // The explicit FFX owner remains authoritative.
    assert(!OwnsScene(reinterpret_cast<HWND>(0x1234)));
    fg.configured=false;
    assert(ReleaseChain(chain)==0 && chains.empty() && observed.empty() && queue.references==1 && !logical_window.load());
    assert(native_calls==6 && buffer.references==1 && !presenting && !twinmeleon::downstream_replay::native_presentation_depth);
    fg.native_features=0;fg.configured=configured;before_present=nullptr;
}
}
