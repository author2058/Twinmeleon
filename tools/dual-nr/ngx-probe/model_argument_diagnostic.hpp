#pragma once
#include "pixel_pair_diagnostic.hpp"
#include "parameter_observer.hpp"
#include "native_call_thunk.hpp"
#include "native_descriptor_heaps.hpp"
#include <map>
#include <mutex>
#include <tlhelp32.h>
#include <MinHook.h>

// Finite diagnostic only. A tail jump keeps caller-sensitive model exports
// direct while observing their actual public parameter object before dispatch.
namespace ngx_model_arguments {
struct Context {unsigned long long source=0;unsigned call=0;bool active=false,host=false;};
inline thread_local Context context;
struct Scope {~Scope(){context.active=false;}};
inline std::string ModuleName(HMODULE module){
    std::wstring path(32768,L'\0');const auto length=GetModuleFileNameW(module,path.data(),static_cast<DWORD>(path.size()));
    if(!length || length>=path.size())throw std::runtime_error("Model diagnostic module path is unavailable");
    path.resize(length);const auto name=std::filesystem::path(path).filename().u8string();return {reinterpret_cast<const char*>(name.data()),name.size()};
}
struct Entry {void* original=nullptr;bool hooked=false,creation=false;std::string module_name;twmn_native_call::Thunk thunk;};
inline auto& entries=*new std::map<void*,std::unique_ptr<Entry>>;
inline auto& mutex=*new std::mutex;
inline void Record(Entry* entry,uintptr_t* registers,uintptr_t*) {
    struct LastErrorScope {DWORD previous=GetLastError();~LastErrorScope(){SetLastError(previous);}} last_error;
    auto* parameters=reinterpret_cast<ngx_abi::Parameters*>(registers[2]);
    auto& settings=ngx_pixels::Config();
    unsigned tag_value=0;ngx_abi::Result tag_result=static_cast<ngx_abi::Result>(0);
    if(!settings.model_tag.empty())tag_result=parameters->Get(settings.model_tag.c_str(),&tag_value);
    unsigned model_reset=0;ngx_abi::Result reset_result=static_cast<ngx_abi::Result>(0);
    if(!settings.model_reset_key.empty())reset_result=parameters->Get(settings.model_reset_key.c_str(),&model_reset);
    if(entry->creation)ngx_pixels::LifecycleEvent("model_create",context.source,context.host,model_reset,reset_result,registers[1]);
    if(!entry->creation && ngx_abi::Succeeded(tag_result) && tag_value){
        auto& history=settings.model_history;
        if(!history.count)history.first=context.source;
        else if(context.source!=history.last && context.source!=history.last+1)++history.gaps;
        history.last=context.source;++history.count;
        if(ngx_abi::Succeeded(reset_result) && model_reset && settings.last_model_reset_source!=context.source){
            ++settings.model_reset_frames;settings.last_model_reset_source=context.source;
            ngx_pixels::LifecycleEvent("model_reset",context.source,context.host,model_reset,reset_result,registers[1]);
        }
        for(auto value:{context.source,static_cast<unsigned long long>(model_reset),static_cast<unsigned long long>(reset_result)}){
            settings.model_digest^=value;settings.model_digest*=1099511628211ull;
        }
        if(!ngx_pixels::ModelReady(GetCurrentProcessId())){
            std::ofstream ready(settings.directory/("model-ready-"+std::to_string(GetCurrentProcessId())+".json"),std::ios::binary);ready.exceptions(std::ios::failbit|std::ios::badbit);
            ready<<"{\"tick_ms\":"<<GetTickCount64()<<",\"source_sequence\":"<<context.source<<",\"field_hex\":\""<<ngx_parameters::NameBytes(settings.model_tag)<<"\",\"getter_result\":"<<static_cast<unsigned>(tag_result)<<",\"value\":"<<tag_value<<",\"observed_model_call\":true}\n";
        }
    }
    const bool startup=settings.trace_early_models && context.source && settings.history.count<=settings.limit;
    if(!context.active && !startup)return;
    std::optional<ngx_parameters::Snapshot> snapshot;bool observed=false;
    {std::scoped_lock lock(ngx_parameters::registry_mutex);observed=ngx_parameters::registry.contains(parameters);}
    if(observed)snapshot=ngx_parameters::Capture(parameters);
    auto* command=reinterpret_cast<ID3D12GraphicsCommandList*>(registers[0]);
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> native_command;
    const auto unwrap=command->QueryInterface(continuation::unwrapped_object,reinterpret_cast<void**>(native_command.GetAddressOf()));
    Microsoft::WRL::ComPtr<ID3D12Device> device,native_device;
    const auto device_status=command->GetDevice(IID_PPV_ARGS(&device));
    if(device)device->QueryInterface(continuation::unwrapped_object,reinterpret_cast<void**>(native_device.GetAddressOf()));
    std::ofstream file(settings.directory/(std::string(context.host?"host-model-":"native-model-")+std::to_string(GetCurrentProcessId())+".jsonl"),std::ios::binary|std::ios::app);
    file.exceptions(std::ios::failbit|std::ios::badbit);
    file<<"{\"tick_ms\":"<<GetTickCount64()<<",\"source_sequence\":"<<context.source<<",\"call\":"<<++context.call<<",\"operation\":\""<<(entry->creation?"create":"evaluate")<<"\",\"command_list\":"<<registers[0]<<",\"startup\":"<<(startup?"true":"false")<<",\"module_hex\":\""<<ngx_parameters::NameBytes(entry->module_name)
        <<"\",\"model_tag_value\":"<<tag_value<<",\"model_tag_result\":"<<static_cast<unsigned>(tag_result)<<",\"model_reset\":"<<model_reset<<",\"model_reset_result\":"<<static_cast<unsigned>(reset_result)<<",\"actual_fields\":[";
    bool fields_comma=false;
    for(const auto& field:settings.model_fields){
        if(fields_comma)file<<',';fields_comma=true;
        file<<"{\"name_hex\":\""<<ngx_parameters::NameBytes(field.name)<<"\",\"kind\":\""<<field.kind<<'"';ngx_abi::Result result{};
        if(field.kind=='r'){
            ID3D12Resource* resource=nullptr;result=parameters->Get(field.name.c_str(),&resource);file<<",\"present\":"<<(resource?"true":"false");
            if(ngx_abi::Succeeded(result) && resource){const auto shape=resource->GetDesc();file<<",\"width\":"<<shape.Width<<",\"height\":"<<shape.Height<<",\"format\":"<<shape.Format;}
        }else{
            unsigned long long bits=0;if(field.kind=='u'){unsigned value=0;result=parameters->Get(field.name.c_str(),&value);bits=ngx_parameters::Bits(value);}
            else{float value=0;result=parameters->Get(field.name.c_str(),&value);bits=ngx_parameters::Bits(value);}
            file<<",\"bits_hex\":\""<<std::hex<<bits<<std::dec<<'"';
        }
        file<<",\"result\":"<<static_cast<unsigned>(result)<<'}';
    }
    file<<"],\"native_command\":"<<reinterpret_cast<uintptr_t>(native_command?native_command.Get():command)
        <<",\"command_unwrap_result\":"<<static_cast<unsigned>(unwrap)<<",\"command_device_result\":"<<static_cast<unsigned>(device_status)
        <<",\"command_device\":"<<reinterpret_cast<uintptr_t>(device.Get())
        <<",\"command_device_native\":"<<reinterpret_cast<uintptr_t>(native_device?native_device.Get():device.Get())<<",\"parameter_observed\":";
    if(!snapshot){file<<"false}\n";return;}
    file<<"true,\"values\":[";bool comma=false;
    for(const auto& value:snapshot->values){
        if(comma)file<<',';comma=true;
        file<<"{\"name_hex\":\""<<ngx_parameters::NameBytes(value.name)<<"\",\"kind\":\""<<ngx_parameters::KindName(value.kind)<<'"';
        if(value.kind==ngx_parameters::Kind::d3d12 && value.bits){
            const auto desc=reinterpret_cast<ID3D12Resource*>(value.bits)->GetDesc();
            file<<",\"width\":"<<desc.Width<<",\"height\":"<<desc.Height<<",\"format\":"<<desc.Format;
        }else if(value.kind<ngx_parameters::Kind::d3d11)file<<",\"bits_hex\":\""<<std::hex<<value.bits<<std::dec<<'"';
        else file<<",\"null\":"<<(value.bits?"false":"true");
        file<<'}';
    }
    file<<"]}\n";
}
inline FARPROC Resolve(HMODULE module,LPCSTR name,FARPROC result,decltype(&GetProcAddress) resolve) {
    if(ngx_pixels::Config().directory.empty() || !result || reinterpret_cast<uintptr_t>(name)<=0xffff)return result;
    const bool creation=std::strcmp(name,"NVSDK_NGX_D3D12_CreateFeature")==0;
    if(!creation && std::strcmp(name,"NVSDK_NGX_D3D12_EvaluateFeature")!=0)return result;
    if(resolve(module,"NVSDK_NGX_D3D12_GetCapabilityParameters") && resolve(module,"NVSDK_NGX_D3D12_AllocateParameters") && resolve(module,"NVSDK_NGX_D3D12_DestroyParameters"))return result;
    const std::scoped_lock lock(mutex);auto& entry=entries[reinterpret_cast<void*>(result)];
    if(!entry){entry=std::make_unique<Entry>();entry->original=reinterpret_cast<void*>(result);entry->creation=creation;entry->module_name=ModuleName(module);entry->thunk.Init(entry.get(),reinterpret_cast<void*>(&Record),&entry->original);}
    return reinterpret_cast<FARPROC>(entry->thunk.memory);
}
inline void Discover(decltype(&GetProcAddress) resolve) {
    if(ngx_pixels::Config().model_tag.empty() || ngx_pixels::ModelReady(GetCurrentProcessId()))return;
    const auto inventory=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE,GetCurrentProcessId());
    if(inventory==INVALID_HANDLE_VALUE)throw std::runtime_error("Model diagnostic module inventory failed");
    MODULEENTRY32W module{};module.dwSize=sizeof(module);
    if(!Module32FirstW(inventory,&module)){CloseHandle(inventory);throw std::runtime_error("Model diagnostic module inventory is empty");}
    do {
        for(const auto name:{"NVSDK_NGX_D3D12_EvaluateFeature","NVSDK_NGX_D3D12_CreateFeature"}){
        const auto target=resolve(module.hModule,name);if(!target)continue;
        const auto wrapper=Resolve(module.hModule,name,target,resolve);if(wrapper==target)continue;
        const std::scoped_lock lock(mutex);auto& entry=*entries.at(reinterpret_cast<void*>(target));if(entry.hooked)continue;
        const auto created=MH_CreateHook(reinterpret_cast<void*>(target),entry.thunk.memory,&entry.original);
        if(created!=MH_OK){CloseHandle(inventory);throw std::runtime_error("Model diagnostic hook create status="+std::to_string(created));}
        const auto enabled=MH_EnableHook(reinterpret_cast<void*>(target));if(enabled!=MH_OK){CloseHandle(inventory);throw std::runtime_error("Model diagnostic hook enable failed");}
        entry.hooked=true;
        }
    }while(Module32NextW(inventory,&module));
    CloseHandle(inventory);
}
}
