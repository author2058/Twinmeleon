#pragma once
#include "../diagnostics/logging.hpp"
#include <d3d12.h>
#include <d3dcommon.h>
#include <wrl/client.h>
#include <cstdio>
#include <new>

namespace twinmeleon::descriptor_heap_diagnostics {
struct Evidence {
    UINT64 object=0,device=0,cpu=0,gpu=0;
    UINT count=0,type=0,flags=0;
    DWORD thread=0;
    void* creation[12]{};
    USHORT creation_count=0;
};
inline void record(const Evidence& value,bool retired,HRESULT result) noexcept {
    if(!logging::Enabled(logging::Level::debug))return;
    void* callers[12]{};
    const USHORT count=retired?CaptureStackBackTrace(1,12,callers,nullptr):0;
    // Every field is fixed-size numeric data; both stacks contain at most12 addresses.
    char text[2048]{};
    int used=sprintf_s(text,"{\"event\":\"descriptor_heap_%s\",\"object\":%llu,\"device\":%llu,\"cpu\":%llu,\"gpu\":%llu,\"count\":%u,\"type\":%u,\"flags\":%u,\"created_thread\":%lu,\"thread\":%lu,\"notifier_result\":%ld,\"creation_stack\":[",
        retired?"retired":"created",value.object,value.device,value.cpu,value.gpu,value.count,value.type,value.flags,value.thread,GetCurrentThreadId(),result);
    for(USHORT i=0;i<value.creation_count;++i)
        used+=sprintf_s(text+used,sizeof(text)-used,"%s%llu",i?",":"",reinterpret_cast<UINT64>(value.creation[i]));
    used+=sprintf_s(text+used,sizeof(text)-used,"],\"retirement_stack\":[");
    for(USHORT i=0;i<count;++i)
        used+=sprintf_s(text+used,sizeof(text)-used,"%s%llu",i?",":"",reinterpret_cast<UINT64>(callers[i]));
    used+=sprintf_s(text+used,sizeof(text)-used,"]}");
    logging::Checkpoint(logging::Level::debug,{text,static_cast<size_t>(used)});
}
inline void CALLBACK retired(void* context) noexcept {
    auto* value=static_cast<Evidence*>(context);
    record(*value,true,S_OK);
    delete value;
}
// The notifier owns only Evidence. It never owns an object/device reference.
inline HRESULT connect(IUnknown* object,Evidence* value) noexcept {
    Microsoft::WRL::ComPtr<ID3DDestructionNotifier> notifier;
    auto result=object->QueryInterface(IID_PPV_ARGS(&notifier));
    if(SUCCEEDED(result))result=notifier->RegisterDestructionCallback(&retired,value,nullptr);
    record(*value,false,result);
    if(FAILED(result))delete value;
    return result;
}
inline void observe(ID3D12Device* device,ID3D12DescriptorHeap* heap) noexcept {
    if(!logging::Enabled(logging::Level::debug))return;
    // Callbacks can run after runtime retirement; keep their code loaded.
    HMODULE module=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&retired),&module))return;
    auto* value=new(std::nothrow) Evidence;
    if(!value){logging::Checkpoint(logging::Level::error,"{\"event\":\"descriptor_heap_diagnostic_allocation_failed\"}");return;}
    const auto description=heap->GetDesc();
    value->object=reinterpret_cast<UINT64>(heap);value->device=reinterpret_cast<UINT64>(device);
    value->cpu=heap->GetCPUDescriptorHandleForHeapStart().ptr;
    if(description.Flags&D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE)value->gpu=heap->GetGPUDescriptorHandleForHeapStart().ptr;
    value->count=description.NumDescriptors;value->type=description.Type;value->flags=description.Flags;
    value->thread=GetCurrentThreadId();value->creation_count=CaptureStackBackTrace(1,12,value->creation,nullptr);
    connect(heap,value);
}
}
