#pragma once
#include "audience_fg_contract.hpp"
#include "native_call_thunk.hpp"
#include "ngx_abi.hpp"
#include <MinHook.h>
#include <shellapi.h>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <stdexcept>

namespace twmn_audience_fg {
inline bool Requested() {
    static const bool requested=[] {
        int count=0;auto arguments=CommandLineToArgvW(GetCommandLineW(),&count);
        if(!arguments)return false;
        bool value=false;
        for(int i=1;i<count;++i)if(_wcsicmp(arguments[i],L"-TwmnAudienceFG2X")==0)value=true;
        LocalFree(arguments);return value;
    }();
    return requested;
}
struct ConstantsSample {CommonConstants values;std::uint64_t serial=0;unsigned viewport=0;};
inline std::mutex constants_mutex;
inline ConstantsSample current_constants;
inline ConstantsSample ReadCurrentConstants(){std::scoped_lock lock(constants_mutex);return current_constants;}
struct ConstantsEntry {void* target=nullptr;void* original=nullptr;twmn_native_call::Thunk thunk;bool hooked=false;};
inline std::mutex entries_mutex;
inline std::map<void*,std::unique_ptr<ConstantsEntry>> constant_entries;
inline void BeforeConstants(ConstantsEntry*,std::uintptr_t* registers,std::uintptr_t*) {
    const auto error=GetLastError();
    CommonConstants values;
    if(ReadConstants(reinterpret_cast<const void*>(registers[0]),values)) {
        const auto* viewport=reinterpret_cast<const std::byte*>(registers[2]);
        const auto id=viewport?*reinterpret_cast<const unsigned*>(viewport+32):~0u;
        if(id==0){std::scoped_lock lock(constants_mutex);current_constants.values=values;current_constants.viewport=id;++current_constants.serial;}
    }
    SetLastError(error);
}
inline ConstantsEntry& ConstantEntry(void* target) {
    std::scoped_lock lock(entries_mutex);
    auto& value=constant_entries[target];
    if(!value){value=std::make_unique<ConstantsEntry>();value->target=value->original=target;
        value->thunk.Init(value.get(),reinterpret_cast<void*>(&BeforeConstants),&value->original);}
    return *value;
}
inline FARPROC ResolveConstants(LPCSTR name,FARPROC result) {
    if(!Requested() || !result || reinterpret_cast<std::uintptr_t>(name)<=0xffff || std::strcmp(name,"slSetConstants")!=0)return result;
    return reinterpret_cast<FARPROC>(ConstantEntry(reinterpret_cast<void*>(result)).thunk.memory);
}
inline void ObserveConstantsModule(HMODULE module,FARPROC(WINAPI* resolve)(HMODULE,LPCSTR)) {
    if(!Requested())return;
    const auto target=resolve(module,"slSetConstants");if(!target)return;
    auto& entry=ConstantEntry(reinterpret_cast<void*>(target));if(entry.hooked)return;
    const auto created=MH_CreateHook(entry.target,entry.thunk.memory,&entry.original);
    if(created==MH_OK) {
        const auto status=MH_QueueEnableHook(entry.target);entry.hooked=status==MH_OK;
        if(status!=MH_OK)throw std::runtime_error("Audience FG constants hook enable status="+std::to_string(status));
    } else throw std::runtime_error("Audience FG constants hook create status="+std::to_string(created));
}
inline void ObserveNgxInputs(std::uint64_t source,const ngx_abi::Parameters* parameters) {
    if(!Requested())return;
    static ULONGLONG last_report=0;
    const auto now=GetTickCount64();if(last_report && now-last_report<10000)return;last_report=now;
    const auto constants=ReadCurrentConstants();
    std::string fields=",\"source\":"+std::to_string(source)+",\"constants_serial\":"+std::to_string(constants.serial)+
        ",\"viewport\":"+std::to_string(constants.viewport)+",\"camera_motion_included\":"+std::to_string(constants.values.camera_motion)+
        ",\"motion_3d\":"+std::to_string(constants.values.motion_3d)+",\"depth_inverted\":"+std::to_string(constants.values.depth_inverted)+
        ",\"sl_mv_scale_x\":"+std::to_string(constants.values.motion_scale[0])+",\"sl_mv_scale_y\":"+std::to_string(constants.values.motion_scale[1]);
    float x=0,y=0;parameters->Get("MV.Scale.X",&x);parameters->Get("MV.Scale.Y",&y);
    fields+=",\"ngx_mv_scale_x\":"+std::to_string(x)+",\"ngx_mv_scale_y\":"+std::to_string(y)+",\"resources\":[";
    bool comma=false;
    for(const char* key:{"Color","Depth","MotionVectors","Output"}) {
        if(comma)fields+=',';comma=true;
        ID3D12Resource* resource=nullptr;parameters->Get(key,&resource);
        const auto desc=resource?resource->GetDesc():D3D12_RESOURCE_DESC{};
        fields+="{\"name\":\""+std::string(key)+"\",\"width\":"+std::to_string(desc.Width)+",\"height\":"+std::to_string(desc.Height)+",\"format\":"+std::to_string(desc.Format)+'}';
    }
    fields+=']';if(report)report("audience_fg_input_contract",fields);
}
}
