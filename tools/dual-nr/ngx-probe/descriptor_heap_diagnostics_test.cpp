#include "../../../src/discovery/d3d12_descriptor_heap_diagnostics.hpp"
#include <cassert>
#include <cstdio>
using namespace twinmeleon::descriptor_heap_diagnostics;
struct Notifier final:ID3DDestructionNotifier {
    ULONG refs=1;
    unsigned callbacks=0;
    bool accept=true;
    PFN_DESTRUCTION_CALLBACK callback=nullptr;
    void* context=nullptr;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** result) override {
        if(!result)return E_POINTER;
        *result=nullptr;
        if(id!=__uuidof(IUnknown) && id!=__uuidof(ID3DDestructionNotifier))return E_NOINTERFACE;
        *result=static_cast<ID3DDestructionNotifier*>(this);AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override{return ++refs;}
    ULONG STDMETHODCALLTYPE Release() override {
        const auto remaining=--refs;
        if(!remaining && callback){++callbacks;callback(context);callback=nullptr;}
        return remaining;
    }
    HRESULT STDMETHODCALLTYPE RegisterDestructionCallback(PFN_DESTRUCTION_CALLBACK fn,void* data,UINT* id) override {
        if(!accept)return E_FAIL;
        callback=fn;context=data;if(id)*id=1;return S_OK;
    }
    HRESULT STDMETHODCALLTYPE UnregisterDestructionCallback(UINT) override{return E_NOTIMPL;}
};
int main() {
    twinmeleon::logging::SetLevel(twinmeleon::logging::Level::info);
    Notifier object;
    assert(SUCCEEDED(connect(&object,new Evidence)));
    assert(object.refs==1 && object.callbacks==0);
    assert(object.Release()==0 && object.callbacks==1);
    Notifier rejected;rejected.accept=false;
    assert(FAILED(connect(&rejected,new Evidence)));
    assert(rejected.refs==1 && rejected.callbacks==0 && !rejected.callback);
    assert(rejected.Release()==0 && rejected.callbacks==0);
    std::puts("heap diagnostic keeps native reference count and retirement timing; rejected registration leaves no callback");
}
