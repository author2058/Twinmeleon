#pragma once
#include "native_call_thunk.hpp"
#include <MinHook.h>
#include <atomic>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>

namespace twmn_source_fg {
// Public FFX API ABI only. No SDK implementation or import library.
// The public source swapchain separates real inputs from physical presents.
// See docs/legal/dependencies.md; periodic reports require diagnostic opt-in.
struct Header {std::uint64_t type;const Header* next;};
struct Resource {void* object;std::uint32_t description[8];std::uint32_t state;};
struct ConfigurePrefix {
    Header header;void* swapchain;void* present;void* present_user;
    void* generate;void* generate_user;bool enabled,asynchronous;
};
struct Present {
    Header header;void* device;void* commands;
    Resource current,ui,output;bool generated;std::uint64_t frame;
};
struct GeneratePrefix {Header header;void* commands;Resource current,first_output;};
static_assert(sizeof(Resource)==48 && offsetof(ConfigurePrefix,enabled)==56);
static_assert(offsetof(Present,generated)==176 && offsetof(Present,frame)==184);
struct Publication {std::uint64_t frame=0;bool known=false,generated=false;};
enum class Kind {configure,present,generate,source_present};
struct Entry {
    void* target=nullptr;void* original=nullptr;Kind kind{};
    twmn_native_call::Thunk thunk;bool hooked=false,attempted=false;
    std::atomic<unsigned> reported{0};
    std::atomic<ULONGLONG> last_report{0};
};
using Report=void(*)(const char*,const std::string&);
struct State {
    std::recursive_mutex mutex;
    std::map<std::pair<void*,Kind>,std::unique_ptr<Entry>> entries;
    std::map<std::uintptr_t,Publication> buffers;
    Report report=nullptr;void(*frame_boundary)(std::uint64_t)=nullptr;
    bool enabled=false,diagnostic=false;
    std::atomic<bool> configured{false};
    std::atomic<unsigned> native_features{0};
    std::atomic<unsigned> deferred_ui{0};
    std::array<std::atomic<unsigned>,3> deferred_by_phase{};
    std::atomic<unsigned> deferred_overlay_drawn{0},deferred_overlay_missed{0};
    std::uint64_t real=0,generated=0;
    std::atomic<std::uint64_t> requests{0};
    std::atomic<std::uint64_t> source_presents{0};
    std::atomic<void*> source_swapchain{nullptr};
};
inline State& Get(){static auto* value=new State;return *value;}
inline bool NativeActive(){return Get().native_features.load(std::memory_order_acquire)!=0;}
inline bool Active(){return NativeActive() || Get().configured.load();}
inline bool NativePresentation(){return NativeActive() && !Get().configured.load();}
inline void Emit(const std::string& fields){if(Get().report)Get().report("source_frame_generation",fields);}
inline void Before(Entry*,std::uintptr_t*,std::uintptr_t*);
inline Entry& GetEntry(void* target,Kind kind) {
    auto& state=Get();std::scoped_lock lock(state.mutex);
    auto& value=state.entries[{target,kind}];
    if(!value){value=std::make_unique<Entry>();value->target=value->original=target;value->kind=kind;
        value->thunk.Init(value.get(),reinterpret_cast<void*>(&Before),&value->original);}
    return *value;
}
inline void Hook(Entry& entry,bool queue) {
    auto& state=Get();std::scoped_lock lock(state.mutex);
    if(entry.attempted)return;entry.attempted=true;
    auto result=MH_CreateHook(entry.target,entry.thunk.memory,&entry.original);
    if(result==MH_OK)result=queue?MH_QueueEnableHook(entry.target):MH_EnableHook(entry.target);
    entry.hooked=result==MH_OK;
    if(!entry.hooked)Emit(",\"operation\":\"observation_hook_failed\",\"status\":"+std::to_string(result));
}
inline void Before(Entry* entry,std::uintptr_t* arguments,std::uintptr_t*) {
    const auto error=GetLastError();struct Restore {DWORD value;~Restore(){SetLastError(value);}} restore{error};
    auto& state=Get();
    if(entry->kind==Kind::source_present) {
        if(!state.configured.load() || arguments[0]!=reinterpret_cast<std::uintptr_t>(state.source_swapchain.load()))return;
        const auto source=++state.source_presents;
        if(state.frame_boundary)state.frame_boundary(source);
        const auto now=GetTickCount64();auto previous=entry->last_report.load();
        if((!previous || (state.diagnostic && now-previous>=10000)) && entry->last_report.compare_exchange_strong(previous,now))
            Emit(",\"operation\":\"source_present\",\"source_presents\":"+std::to_string(source)+
                ",\"generation_requests\":"+std::to_string(state.requests.load())+
                ",\"present_flags\":"+std::to_string(arguments[2]));
        return;
    }
    if(entry->kind==Kind::configure) {
        const auto* header=reinterpret_cast<const Header*>(arguments[1]);
        if(!header || header->type!=0x00020002)return;
        const auto& config=*reinterpret_cast<const ConfigurePrefix*>(header);
        state.source_swapchain=config.swapchain;
        if(state.configured.exchange(config.enabled)!=config.enabled && state.frame_boundary)state.frame_boundary(0);
        const unsigned bit=config.enabled?2u:1u;
        if(!(entry->reported.fetch_or(bit)&bit))Emit(",\"operation\":\"configure\",\"enabled\":"+
            std::string(config.enabled?"true":"false")+",\"context\":"+std::to_string(arguments[0])+
            ",\"swapchain\":"+std::to_string(reinterpret_cast<std::uintptr_t>(config.swapchain))+
            ",\"present_callback\":"+std::to_string(reinterpret_cast<std::uintptr_t>(config.present))+
            ",\"generation_callback\":"+std::to_string(reinterpret_cast<std::uintptr_t>(config.generate)));
        if(config.present)Hook(GetEntry(config.present,Kind::present),false);
        if(config.generate)Hook(GetEntry(config.generate,Kind::generate),false);
        if(config.swapchain) {
            // Standard IDXGISwapChain::Present on the object provided by the
            // public FFX contract. Its internal physical chain is not an owner.
            auto** table=*static_cast<void***>(config.swapchain);
            Hook(GetEntry(table[8],Kind::source_present),false);
        }
        return;
    }
    if(entry->kind==Kind::generate) {
        const auto* params=reinterpret_cast<const GeneratePrefix*>(arguments[0]);
        if(!params || params->header.type!=0x00020003)return;
        const auto request=++state.requests;
        const auto now=GetTickCount64();auto previous=entry->last_report.load();
        if((!previous || (state.diagnostic && now-previous>=10000)) && entry->last_report.compare_exchange_strong(previous,now))
            Emit(",\"operation\":\"generation_callback\",\"requests\":"+std::to_string(request)+
                ",\"source_color\":"+std::to_string(reinterpret_cast<std::uintptr_t>(params->current.object))+
                ",\"first_output\":"+std::to_string(reinterpret_cast<std::uintptr_t>(params->first_output.object)));
        return;
    }
    const auto* params=reinterpret_cast<const Present*>(arguments[0]);
    if(!params || params->header.type!=0x00020005)return;
    std::uint64_t real=0,generated=0;
    {std::scoped_lock lock(state.mutex);
        state.buffers[reinterpret_cast<std::uintptr_t>(params->output.object)]={params->frame,true,params->generated};
        if(params->generated)++state.generated;else ++state.real;
        real=state.real;generated=state.generated;}
    const unsigned bit=params->generated?2u:1u;
    if(!(entry->reported.fetch_or(bit)&bit))Emit(",\"operation\":\"present_callback\",\"frame\":"+std::to_string(params->frame)+
        ",\"generated\":"+std::string(params->generated?"true":"false")+
        ",\"back_buffer\":"+std::to_string(reinterpret_cast<std::uintptr_t>(params->output.object))+
        ",\"current_buffer\":"+std::to_string(reinterpret_cast<std::uintptr_t>(params->current.object))+
        ",\"real_callbacks\":"+std::to_string(real)+",\"generated_callbacks\":"+std::to_string(generated));
}
inline void Begin(Report report,void(*boundary)(std::uint64_t)) {
    auto& state=Get();state.report=report;state.frame_boundary=boundary;state.enabled=true;
    wchar_t flag[2]{};state.diagnostic=GetEnvironmentVariableW(L"TWINMELEON_GAME_FG_DIAGNOSTICS",flag,2)==1 && flag[0]==L'1';
}
inline FARPROC Resolve(HMODULE,LPCSTR name,FARPROC result) {
    if(!Get().enabled || !result || reinterpret_cast<std::uintptr_t>(name)<=0xffff || std::strcmp(name,"ffxConfigure")!=0)return result;
    return reinterpret_cast<FARPROC>(GetEntry(reinterpret_cast<void*>(result),Kind::configure).thunk.memory);
}
inline void ObserveModule(HMODULE module,FARPROC(WINAPI* resolve)(HMODULE,LPCSTR)) {
    if(!Get().enabled)return;
    if(const auto target=resolve(module,"ffxConfigure"))Hook(GetEntry(reinterpret_cast<void*>(target),Kind::configure),true);
}
inline Publication Read(std::uintptr_t resource) {
    auto& state=Get();if(!state.enabled)return {};
    std::scoped_lock lock(state.mutex);
    const auto found=state.buffers.find(resource);return found==state.buffers.end()?Publication{}:found->second;
}
}
