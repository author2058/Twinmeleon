#pragma once

#include "output_observation.hpp"
#include <DirectML.h>
#include <mutex>

namespace tmln_directml {
using Microsoft::WRL::ComPtr;
using Create = decltype(&DMLCreateDevice);
using Create1 = decltype(&DMLCreateDevice1);
using CreateTable = HRESULT (STDMETHODCALLTYPE*)(IDMLDevice*,const DML_BINDING_TABLE_DESC*,REFIID,void**);
using CreateRecorder = HRESULT (STDMETHODCALLTYPE*)(IDMLDevice*,REFIID,void**);
using ResetTable = HRESULT (STDMETHODCALLTYPE*)(IDMLBindingTable*,const DML_BINDING_TABLE_DESC*);
using Dispatch = void (STDMETHODCALLTYPE*)(IDMLCommandRecorder*,ID3D12CommandList*,IDMLDispatchable*,IDMLBindingTable*);
inline std::atomic<Create> create=nullptr;
inline std::atomic<Create1> create1=nullptr;
inline CreateTable create_table=nullptr;
inline CreateRecorder create_recorder=nullptr;
inline ResetTable reset_table=nullptr;
inline Dispatch dispatch=nullptr;
inline ID3D12Device* wrapper=nullptr;
inline ID3D12Device* native=nullptr;
inline reshade::api::device* graphics=nullptr;
inline std::mutex setup;
inline constexpr GUID adapted={0xbc13937e,0x502f,0x4cfd,{0x8e,0xf3,0xe6,0x60,0x65,0xc1,0xf0,0xb6}};
inline constexpr auto marker=1u;

inline bool Adapted(IDMLObject* object) {
    uint32_t value=0, size=sizeof(value);
    return SUCCEEDED(object->GetPrivateData(adapted,&size,&value))&&size==sizeof(value)&&value==marker;
}
inline void Mark(IDMLObject* object) {
    ngx_host::Check(object->SetPrivateData(adapted,sizeof(marker),&marker),"Mark native DirectML object");
}

inline bool Translate(const DML_BINDING_TABLE_DESC& input,DML_BINDING_TABLE_DESC& output) {
    output=input;
    const auto exposed=input.CPUDescriptorHandle.ptr;
    if(!input.SizeInDescriptors || !exposed)return true;
    // ReShade 6.8 encodes the heap index and byte offset in a shader-visible
    // CBV/SRV/UAV CPU handle. Native GPU handles require no translation.
    if((exposed&7)!=4 || (exposed>>56)!=0)return true;
    reshade::api::descriptor_heap cpu_heap{};
    uint32_t cpu_offset=0;
    graphics->get_descriptor_heap_offset({exposed|0xF000000000000000ull},0,0,&cpu_heap,&cpu_offset);
    if(!cpu_heap.handle)return false;
    auto* heap=reinterpret_cast<ID3D12DescriptorHeap*>(cpu_heap.handle);
    const auto info=heap->GetDesc();
    if(info.Type!=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV || cpu_offset>=info.NumDescriptors ||
        input.SizeInDescriptors>info.NumDescriptors-cpu_offset)return false;
    const auto stride=native->GetDescriptorHandleIncrementSize(info.Type);
    output.CPUDescriptorHandle.ptr=heap->GetCPUDescriptorHandleForHeapStart().ptr+static_cast<SIZE_T>(cpu_offset)*stride;
    return true;
}

inline HRESULT STDMETHODCALLTYPE Reset(IDMLBindingTable* table,const DML_BINDING_TABLE_DESC* desc) {
    if(!desc || !Adapted(table))return reset_table(table,desc);
    DML_BINDING_TABLE_DESC translated{};
    if(!Translate(*desc,translated))return E_INVALIDARG;
    return reset_table(table,&translated);
}
inline void STDMETHODCALLTYPE Record(IDMLCommandRecorder* recorder,ID3D12CommandList* list,
    IDMLDispatchable* target,IDMLBindingTable* bindings) {
    ComPtr<ID3D12CommandList> original;
    if(list && Adapted(recorder))
        list->QueryInterface(continuation::unwrapped_object,reinterpret_cast<void**>(original.GetAddressOf()));
    dispatch(recorder,original?original.Get():list,target,bindings);
}
inline HRESULT STDMETHODCALLTYPE Table(IDMLDevice* device,const DML_BINDING_TABLE_DESC* desc,REFIID iid,void** out) {
    if(!Adapted(device))return create_table(device,desc,iid,out);
    DML_BINDING_TABLE_DESC translated{};
    if(desc && !Translate(*desc,translated)) {
        static std::atomic<bool> reported=false;
        if(!reported.exchange(true))twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::error)
            <<"{\"event\":\"host_directml_binding_rejected\",\"cpu\":"<<desc->CPUDescriptorHandle.ptr
            <<",\"gpu\":"<<desc->GPUDescriptorHandle.ptr<<",\"count\":"<<desc->SizeInDescriptors<<"}"<<std::endl;
        return E_INVALIDARG;
    }
    const auto result=create_table(device,desc?&translated:nullptr,iid,out);
    if(SUCCEEDED(result)&&iid==__uuidof(IDMLBindingTable)&&out&&*out) {
        auto* table=static_cast<IDMLBindingTable*>(*out);
        try {
            std::scoped_lock lock(setup);
            ngx_output::Hook(table,12,reinterpret_cast<void*>(&Reset),reset_table);
            Mark(table);
        } catch(const std::exception&) {
            table->Release();*out=nullptr;
            return E_FAIL;
        }
    }
    return result;
}
inline HRESULT STDMETHODCALLTYPE Recorder(IDMLDevice* device,REFIID iid,void** out) {
    const auto result=create_recorder(device,iid,out);
    if(SUCCEEDED(result)&&Adapted(device)&&iid==__uuidof(IDMLCommandRecorder)&&out&&*out) {
        auto* recorder=static_cast<IDMLCommandRecorder*>(*out);
        try {
            std::scoped_lock lock(setup);
            ngx_output::Hook(recorder,8,reinterpret_cast<void*>(&Record),dispatch);
            Mark(recorder);
        } catch(const std::exception&) {
            recorder->Release();*out=nullptr;
            return E_FAIL;
        }
    }
    return result;
}
inline HRESULT Prepare(HRESULT result,REFIID iid,void** out) {
    if(FAILED(result)||!out||!*out)return result;
    auto* device=static_cast<IDMLDevice*>(*out);
    try {
        std::scoped_lock lock(setup);
        ngx_output::Hook(device,12,reinterpret_cast<void*>(&Table),create_table);
        ngx_output::Hook(device,11,reinterpret_cast<void*>(&Recorder),create_recorder);
        Mark(device);
        twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)
            <<"{\"event\":\"host_directml_native_device\",\"interface_version\":"<<(iid==__uuidof(IDMLDevice1)?1:0)<<"}"<<std::endl;
    } catch(const std::exception&) {
        device->Release();*out=nullptr;
        return E_FAIL;
    }
    return result;
}
inline bool NeedsNative(ID3D12Device* device,REFIID iid) {
    return device==wrapper&&(iid==__uuidof(IDMLDevice)||iid==__uuidof(IDMLDevice1));
}
inline HRESULT WINAPI CreateOnNative(ID3D12Device* device,DML_CREATE_DEVICE_FLAGS flags,REFIID iid,void** out) {
    const auto next=create.load();
    if(!NeedsNative(device,iid))return next(device,flags,iid,out);
    return Prepare(next(native,flags,iid,out),iid,out);
}
inline HRESULT WINAPI Create1OnNative(ID3D12Device* device,DML_CREATE_DEVICE_FLAGS flags,DML_FEATURE_LEVEL level,REFIID iid,void** out) {
    const auto next=create1.load();
    if(!NeedsNative(device,iid))return next(device,flags,level,iid,out);
    return Prepare(next(native,flags,level,iid,out),iid,out);
}

inline bool IsSystemDirectML(HMODULE module) {
    wchar_t expected[MAX_PATH]{},path[MAX_PATH]{};
    const auto length=GetSystemDirectoryW(expected,MAX_PATH);
    constexpr wchar_t suffix[]=L"\\DirectML.dll";
    if(!length || length+std::size(suffix)>MAX_PATH)return false;
    std::copy(std::begin(suffix),std::end(suffix),expected+length);
    const auto actual=GetModuleFileNameW(module,path,MAX_PATH);
    return actual && actual<MAX_PATH && _wcsicmp(path,expected)==0;
}

inline FARPROC Resolve(HMODULE module,LPCSTR name,FARPROC original) {
    if(!original || reinterpret_cast<uintptr_t>(name)<=0xffff || std::strncmp(name,"DMLCreateDevice",15)!=0)return original;
    const bool extended=std::strcmp(name,"DMLCreateDevice1")==0;
    if(!extended && std::strcmp(name,"DMLCreateDevice")!=0)return original;
    if(!IsSystemDirectML(module))return original;
    // Keep installed DirectML object continuations valid through plug-in teardown.
    HMODULE pinned=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN|GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
        reinterpret_cast<LPCWSTR>(original),&pinned))return original;
    if(extended) {
        create1.store(reinterpret_cast<Create1>(original));
        return reinterpret_cast<FARPROC>(&Create1OnNative);
    }
    create.store(reinterpret_cast<Create>(original));
    return reinterpret_cast<FARPROC>(&CreateOnNative);
}

inline void Bind(ID3D12Device* supplied,ID3D12Device* underlying,reshade::api::device* api) {
    if(!supplied || !underlying || supplied==underlying || !api)return;
    wrapper=supplied;
    native=underlying;
    graphics=api;
    ngx_observation::resolve_host_graphics_export=&Resolve;
}
}
