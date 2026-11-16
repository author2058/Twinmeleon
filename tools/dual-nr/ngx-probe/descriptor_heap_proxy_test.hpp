#pragma once
// Owned test proxy for the existing ReShade COM unwrapping contract.
struct TestHeapProxy final:ID3D12DescriptorHeap {
    ID3D12DescriptorHeap* native;
    unsigned references=1;
    explicit TestHeapProxy(ID3D12DescriptorHeap* value):native(value){}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** output) override {
        if(id==continuation::unwrapped_object){native->AddRef();*output=native;return S_OK;}
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override{return ++references;}
    ULONG STDMETHODCALLTYPE Release() override{return --references;}
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID id,UINT* bytes,void* data) override{return native->GetPrivateData(id,bytes,data);}
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID id,UINT bytes,const void* data) override{return native->SetPrivateData(id,bytes,data);}
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID id,const IUnknown* data) override{return native->SetPrivateDataInterface(id,data);}
    HRESULT STDMETHODCALLTYPE SetName(LPCWSTR name) override{return native->SetName(name);}
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID id,void** output) override{return native->GetDevice(id,output);}
    D3D12_DESCRIPTOR_HEAP_DESC STDMETHODCALLTYPE GetDesc() override{return native->GetDesc();}
    D3D12_CPU_DESCRIPTOR_HANDLE STDMETHODCALLTYPE GetCPUDescriptorHandleForHeapStart() override{return native->GetCPUDescriptorHandleForHeapStart();}
    D3D12_GPU_DESCRIPTOR_HANDLE STDMETHODCALLTYPE GetGPUDescriptorHandleForHeapStart() override{return native->GetGPUDescriptorHandleForHeapStart();}
};
