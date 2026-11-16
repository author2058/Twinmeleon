#pragma once
#include <d3d11_4.h>
#include "native_call_thunk.hpp"
#include "native_ui_d3d11.hpp"
#include <array>
#include <memory>

namespace ngx_output::d3d11 {
inline ID3D11Resource* target=nullptr;
inline ID3D11DeviceContext* contract=nullptr;
inline ID3D11DeviceContext* contract_proxy=nullptr;
inline bool observe_ui=false;
inline unsigned ui_probe_records=0;
struct ContextState {
    std::vector<ID3D11Resource*> resources;
    std::array<ID3D11RenderTargetView*,D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT> views{};
    ID3D11DepthStencilView* depth_view=nullptr;
    ngx_ui::d3d11::State ui;
};
inline std::map<ID3D11DeviceContext*,ContextState> targets;
inline bool Target(ID3D11DeviceContext* context) {std::scoped_lock lock(mutex);const auto it=targets.find(context);return it!=targets.end() && std::find(it->second.resources.begin(),it->second.resources.end(),target)!=it->second.resources.end();}
inline void Write(ID3D11DeviceContext* context,unsigned bits,bool scene) {
    std::scoped_lock lock(mutex);if(!recording || !target)return;if(!(contract?(context==contract || context==contract_proxy):scene))return;
    // Immediate-context commands are submitted in order; the common completion
    // fence still proves GPU completion before publishing the returned image.
    submitted|=bits;
}
inline void Bind(ID3D11DeviceContext* context,UINT count,ID3D11RenderTargetView* const* views,ID3D11DepthStencilView* depth) {
    std::scoped_lock lock(mutex);auto& current=targets[context];auto& values=current.resources;values.clear();
    if(observe_ui){
        const bool same=count==1 && views && views[0] && current.ui.draw.targets==1 && current.views[0]==views[0];
        current.views.fill(nullptr);current.depth_view=depth;current.ui.draw.targets=count;
        for(UINT i=0;views && i<count;++i)current.views.at(i)=views[i];
        if(!same){current.ui.format=DXGI_FORMAT_UNKNOWN;if(count==1 && views && views[0]){D3D11_RENDER_TARGET_VIEW_DESC desc{};views[0]->GetDesc(&desc);current.ui.format=desc.Format;}}
    }
    for(UINT i=0;views && i<count;++i)if(views[i]){ID3D11Resource* resource=nullptr;views[i]->GetResource(&resource);values.push_back(resource);resource->Release();}
}
inline void ProbeDraw(ID3D11DeviceContext* context,bool indexed,unsigned instances,unsigned count) {
    if(!observe_ui || !UiProbeEnabled() || ui_probe_records==16 || !recording || contract || !Target(context))return;
    auto& state=targets[context].ui;
    if(state.layout){if(state.attributes.reported)return;state.attributes.reported=true;ngx_ui::d3d11::Store(state.layout,state.attributes);}
    else {if(state.empty_layout_reported)return;state.empty_layout_reported=true;}
    ++ui_probe_records;
    const auto& state_contract=state.draw;
    twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)<<"{\"event\":\"host_scene_draw_probe\",\"api\":11,\"epoch\":"<<epoch
        <<",\"indexed\":"<<(indexed?"true":"false")<<",\"instances\":"<<instances<<",\"count\":"<<count
        <<",\"known\":"<<(state.attributes.known?"true":"false")<<",\"alpha_ui_contract\":"<<(state_contract.Overlay()?"true":"false")
        <<",\"alpha_blend\":"<<(state_contract.alpha_blend?"true":"false")<<",\"alpha_union\":"<<(state_contract.alpha_union?"true":"false")
        <<",\"depth\":"<<(state_contract.depth?"true":"false")<<",\"stencil\":"<<(state_contract.stencil?"true":"false")
        <<",\"triangles\":"<<(state_contract.triangles?"true":"false")<<",\"targets\":"<<state_contract.targets<<",\"vector2_attributes\":"<<state_contract.vector2_attributes
        <<",\"color_attributes\":"<<state_contract.color_attributes<<",\"format\":"<<state.format<<",\"before_public_gui\":true}"<<std::endl;
}
// D3D11 can switch its context method table (for example, synchronization
// mode). Keep an address-specific continuation rather than overwriting a
// single global original when the active public entry changes.
struct CommandHook {unsigned slot=0;void* original=nullptr;twmn_native_call::Thunk thunk;};
inline auto& command_hooks=*new std::map<void*,std::unique_ptr<CommandHook>>;
inline thread_local CommandHook* layout_call=nullptr;
inline thread_local CommandHook* ui_draw_call=nullptr;
inline thread_local bool owned_ui_commands=false;
inline bool AcceptsUi(ID3D11DeviceContext* context,bool indexed,unsigned instances) {
    const auto* layer=ngx_ui::d3d11::DrawLayer::active;if(!layer)return false;
    const auto found=targets.find(context);
    return found!=targets.end() && found->second.resources.size()==1 && layer->Accepts(found->second.ui,found->second.resources[0],indexed,instances);
}
template<class Emit> inline void EmitUi(ID3D11DeviceContext* context,Emit emit) {
    std::scoped_lock lock(mutex);
    if(!AcceptsUi(context,true,1)){emit();Write(context,1,Target(context));return;}
    auto* layer=ngx_ui::d3d11::DrawLayer::active;const auto& state=targets.at(context);
    using BindTargets=void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*,UINT,ID3D11RenderTargetView* const*,ID3D11DepthStencilView*);
    const auto address=(*reinterpret_cast<void***>(context))[33];
    const auto original=reinterpret_cast<BindTargets>(command_hooks.at(address)->original);
    // Protected-context entry points can reenter another observed dispatch
    // mode. These temporary commands belong to this layer, not the caller.
    struct OwnCommands {bool previous=owned_ui_commands;OwnCommands(){owned_ui_commands=true;}~OwnCommands(){owned_ui_commands=previous;}} own_commands;
    if(!layer->draws){const float transparent[4]{};context->ClearRenderTargetView(layer->target,transparent);}
    // Bypass our observer for the temporary binding; its cached caller state
    // must continue to describe the scene after this one redirected draw.
    original(context,1,&layer->target,nullptr);emit();original(context,1,state.views.data(),state.depth_view);++layer->draws;
}
using DrawIndices=void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*,UINT,UINT,INT);
inline void STDMETHODCALLTYPE DrawUiIndices(ID3D11DeviceContext* context,UINT count,UINT start,INT base) {
    const auto original=reinterpret_cast<DrawIndices>(ui_draw_call->original);
    EmitUi(context,[&]{original(context,count,start,base);});
}
using DrawInstances=void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*,UINT,UINT,UINT,INT,UINT);
inline void STDMETHODCALLTYPE DrawUiInstances(ID3D11DeviceContext* context,UINT count,UINT instances,UINT start,INT base,UINT first) {
    const auto original=reinterpret_cast<DrawInstances>(ui_draw_call->original);
    EmitUi(context,[&]{original(context,count,instances,start,base,first);});
}
using CreateLayout=HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*,const D3D11_INPUT_ELEMENT_DESC*,UINT,const void*,SIZE_T,ID3D11InputLayout**);
inline HRESULT STDMETHODCALLTYPE CreateInputLayout(ID3D11Device* device,const D3D11_INPUT_ELEMENT_DESC* desc,UINT count,const void* code,SIZE_T bytes,ID3D11InputLayout** output) {
    const auto original=reinterpret_cast<CreateLayout>(layout_call->original);
    const auto result=original(device,desc,count,code,bytes,output);
    if(SUCCEEDED(result) && output && *output)ngx_ui::d3d11::Store(*output,ngx_ui::d3d11::Describe(desc,count));
    return result;
}
inline void* Observe(CommandHook* hook,uintptr_t* args,uintptr_t*) {
    if(owned_ui_commands)return hook->original;
    if(hook->slot==1000){layout_call=hook;return reinterpret_cast<void*>(&CreateInputLayout);}
    auto* context=reinterpret_cast<ID3D11DeviceContext*>(args[0]);
    std::scoped_lock lock(mutex);
    switch(hook->slot) {
    case 12:case 13:if(args[1]){ProbeDraw(context,hook->slot==12,1,static_cast<unsigned>(args[1]));if(AcceptsUi(context,hook->slot==12,1)){ui_draw_call=hook;return reinterpret_cast<void*>(&DrawUiIndices);}Write(context,1,Target(context));}break;
    case 20:case 21:if(args[1] && args[2]){ProbeDraw(context,hook->slot==20,static_cast<unsigned>(args[2]),static_cast<unsigned>(args[1]));if(AcceptsUi(context,hook->slot==20,static_cast<unsigned>(args[2]))){ui_draw_call=hook;return reinterpret_cast<void*>(&DrawUiInstances);}Write(context,1,Target(context));}break;
    case 17:targets[context].ui.Input(reinterpret_cast<ID3D11InputLayout*>(args[1]));break;
    case 24:{const auto topology=static_cast<D3D11_PRIMITIVE_TOPOLOGY>(args[1]);targets[context].ui.draw.triangles=topology==D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST || topology==D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;break;}
    case 33:case 34:if(args[1]!=D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL)Bind(context,static_cast<UINT>(args[1]),reinterpret_cast<ID3D11RenderTargetView* const*>(args[2]),reinterpret_cast<ID3D11DepthStencilView*>(args[3]));break;
    case 35:targets[context].ui.Blend(reinterpret_cast<ID3D11BlendState*>(args[1]));break;
    case 36:targets[context].ui.Depth(reinterpret_cast<ID3D11DepthStencilState*>(args[1]));break;
    case 41:if(args[1] && args[2] && args[3])Write(context,8,false);break;
    case 46:case 47:Write(context,2,reinterpret_cast<ID3D11Resource*>(args[1])==target);break;
    case 50:{ComPtr<ID3D11Resource> resource;reinterpret_cast<ID3D11RenderTargetView*>(args[1])->GetResource(&resource);Write(context,4,resource.Get()==target);break;}
    case 58:Write(context,16,false);break;
    case 110:{auto& state=targets[context];state.resources.clear();state.views.fill(nullptr);state.depth_view=nullptr;state.ui={};break;}
    }
    return hook->original;
}
inline bool InstallCommand(void* address,unsigned slot) {
    if(command_hooks.contains(address))return false;
    auto item=std::make_unique<CommandHook>();item->slot=slot;item->thunk.Init(item.get(),reinterpret_cast<void*>(&Observe),&item->original,true);
    const auto created=MH_CreateHook(address,item->thunk.memory,&item->original);if(created!=MH_OK)throw std::runtime_error("D3D11 output observation hook status="+std::to_string(created));
    command_hooks.emplace(address,std::move(item));
    const auto queued=MH_QueueEnableHook(address);if(queued!=MH_OK)throw std::runtime_error("D3D11 output observation queue status="+std::to_string(queued));
    return true;
}
inline void Install(ID3D11DeviceContext* context) {
    if(!context || context->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return;
    auto** table=*reinterpret_cast<void***>(context);
    bool changed=false;
    const auto initialized=MH_Initialize();if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED)throw std::runtime_error("D3D11 output observation initialize failed");
    if(observe_ui){
        if(!command_hooks.contains(table[17])){ComPtr<ID3D11Device> device;context->GetDevice(&device);changed|=InstallCommand((*reinterpret_cast<void***>(device.Get()))[11],1000);}
        for(unsigned slot:{17u,24u,35u,36u,110u})changed|=InstallCommand(table[slot],slot);
    }
    for(unsigned slot:{12u,13u,20u,21u,33u,34u,41u,46u,47u,50u,58u})changed|=InstallCommand(table[slot],slot);
    if(!changed)return;
    const auto enabled=MH_ApplyQueued();if(enabled!=MH_OK)throw std::runtime_error("D3D11 output observation enable status="+std::to_string(enabled));

}
// ReShade's DX11 Present enters ID3D11Multithread after our caller-side
// checkpoint. Observe both public context dispatch modes once at setup.
inline void InstallRuntimeModes(ID3D11DeviceContext* context,bool native_ui=true) {
    observe_ui=native_ui || UiProbeEnabled();
    Install(context);ComPtr<ID3D11Multithread> threading;
    Check(context->QueryInterface(IID_PPV_ARGS(&threading)),"D3D11 observation synchronization interface");
    const auto previous=threading->SetMultithreadProtected(TRUE);
    struct Restore {ID3D11Multithread* value;BOOL previous;bool entered=false;~Restore(){if(entered)value->Leave();value->SetMultithreadProtected(previous);}} restore{threading.Get(),previous};
    Install(context);threading->Enter();restore.entered=true;Install(context);
}
// Published experimental driver ABI, used here to observe an existing launch.
// No SDK headers/library, private offsets or new compute requests.
using Cubin=int(__cdecl*)(ID3D11DeviceContext*,void*,unsigned,unsigned,unsigned,const void*,unsigned,const void* const*,unsigned,const void* const*,unsigned);
inline Cubin cubin=nullptr;
inline int __cdecl LaunchCubin(ID3D11DeviceContext* c,void* shader,unsigned x,unsigned y,unsigned z,const void* params,unsigned bytes,const void* const* reads,unsigned read_count,const void* const* writes,unsigned write_count) {
    const auto result=cubin(c,shader,x,y,z,params,bytes,reads,read_count,writes,write_count);
    if(result==0 && x && y && z)Write(c,32,false);return result;
}
inline void InstallDriverCommands() {
    if(cubin)return;
    const auto module=GetModuleHandleW(L"nvapi64.dll");if(!module)return;
    using Query=void*(__cdecl*)(unsigned);const auto query=reinterpret_cast<Query>(GetProcAddress(module,"nvapi_QueryInterface"));if(!query)return;
    if(auto entry=query(0x427e236d))HookAddress(entry,reinterpret_cast<void*>(&LaunchCubin),cubin);
}
inline void Begin(ID3D11Resource* resource,ID3D11DeviceContext* context,bool ngx_contract=false,ID3D11DeviceContext* proxy=nullptr) {
    Install(context);std::scoped_lock lock(mutex);ngx_output::Begin(nullptr);cross_api_evaluation=ngx_contract;
    target=resource;contract=ngx_contract?context:nullptr;contract_proxy=ngx_contract?proxy:nullptr;
}
}
