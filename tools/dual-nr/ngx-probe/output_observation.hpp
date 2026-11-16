#pragma once
#include "host_contract.hpp"
#include <reshade_api.hpp>
#include "observation_diagnostics.hpp"
#include "native_ui_draw_layer.hpp"
#include "native_entry_hook.hpp"
#include <intrin.h>
#include <MinHook.h>
#include <algorithm>
#include <map>
#include <mutex>
#include <sstream>
#include <vector>
#include "../../../src/diagnostics/frame_timeline.hpp"

namespace ngx_output {
// Observe public D3D12 command submission in the isolated host. Scene seeding,
// result capture and GUI are outside the observation window. No plugin names,
// private addresses, pixel readback or event-subscription guesses enter it.
using namespace ngx_host;
inline std::recursive_mutex mutex;
struct Recording { std::vector<SIZE_T> rtvs; SIZE_T depth=0; unsigned epoch=0,writes=0; bool render_pass=false; ID3D12PipelineState* pipeline=nullptr; ngx_ui::PipelineContract pipeline_contract; };
inline std::map<ID3D12GraphicsCommandList*,Recording> recordings;
inline std::map<SIZE_T,ID3D12Resource*> rtvs;
inline unsigned stride=0,epoch=0,submitted=0,recorded_writes=0;
inline bool recording=false,ngx=false;
inline thread_local bool cross_api_evaluation=false;
inline ID3D12GraphicsCommandList* ngx_list=nullptr;
inline ID3D12GraphicsCommandList* ngx_proxy_list=nullptr;
inline ID3D12Resource* target=nullptr;
inline std::vector<void*> installed;

// Explicit finite diagnostic: record the public graphics contract of scene
// draws before the existing observation window closes at the GUI boundary.
// No shader identity or plugin-specific state participates in this probe.
inline bool UiProbeEnabled() {
    static const bool enabled=[] {wchar_t value[2]{};return GetEnvironmentVariableW(L"TWINMELEON_HOST_UI_PROBE",value,2)==1 && value[0]==L'1';}();
    return enabled;
}
inline bool RenderTarget(ID3D12GraphicsCommandList* list);
inline void ProbeDraw(ID3D12GraphicsCommandList* list,bool indexed,unsigned count) {
    if(!UiProbeEnabled() || !recording || ngx || !RenderTarget(list))return;
    auto& current=recordings[list];auto& pipeline=current.pipeline_contract;
    if(!pipeline.known || pipeline.reported)return;
    pipeline.reported=true;ngx_ui::Store(current.pipeline,pipeline);
    std::ostringstream report;
    report<<"{\"event\":\"host_scene_draw_probe\",\"epoch\":"<<epoch
        <<",\"list\":"<<reinterpret_cast<uintptr_t>(list)<<",\"target\":"<<reinterpret_cast<uintptr_t>(target)
        <<",\"pipeline\":"<<reinterpret_cast<uintptr_t>(current.pipeline)<<",\"indexed\":"<<(indexed?"true":"false")<<",\"count\":"<<count
        <<",\"known\":true,\"alpha_ui_contract\":"<<(pipeline.draw.Overlay()?"true":"false")
        <<",\"format\":"<<pipeline.format<<",\"before_public_gui\":true}";
    twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)<<report.str()<<std::endl;
}

template<class Function> inline void HookAddress(void* address,void* replacement,Function& original) {
    if(std::find(installed.begin(),installed.end(),address)!=installed.end())return;
    const auto initialized=MH_Initialize();
    if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED)throw std::runtime_error("Output observation initialize status="+std::to_string(initialized));
    const auto created=MH_CreateHook(address,replacement,reinterpret_cast<void**>(&original));
    if(created!=MH_OK)throw std::runtime_error("Output observation hook status="+std::to_string(created));
    twmn_native_entry::Activate(address,"Output observation");
    installed.push_back(address);
}
template<class Function> inline void Hook(void* object,unsigned slot,void* replacement,Function& original) {
    HookAddress((*reinterpret_cast<void***>(object))[slot],replacement,original);
}

inline bool RenderTarget(ID3D12GraphicsCommandList* list) {
    const auto found=recordings.find(list);if(found==recordings.end())return false;
    for(const auto handle:found->second.rtvs){const auto view=rtvs.find(handle);if(view!=rtvs.end() && view->second==target)return true;}
    return false;
}
inline void Write(ID3D12GraphicsCommandList* list,unsigned bits,bool scene_target) {
    std::scoped_lock lock(mutex);if(!recording || !(cross_api_evaluation || (ngx?list==ngx_list:scene_target)))return;
    recorded_writes|=bits;
    auto& item=recordings[list];if(item.epoch!=epoch){item.epoch=epoch;item.writes=0;}item.writes|=bits;
}
using Reset=HRESULT(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,ID3D12CommandAllocator*,ID3D12PipelineState*);
inline Reset reset=nullptr;
inline HRESULT STDMETHODCALLTYPE ResetList(ID3D12GraphicsCommandList* list,ID3D12CommandAllocator* allocator,ID3D12PipelineState* state) {
    const auto result=reset(list,allocator,state);
    if(SUCCEEDED(result)) {
        std::scoped_lock lock(mutex);recordings.erase(list);
        const auto contract=ngx_ui::Read(state);
        if(contract.known && (contract.draw.Overlay() || UiProbeEnabled())) {
            auto& current=recordings[list];current.pipeline=state;current.pipeline_contract=contract;
        }
    }
    return result;
}
using GraphicsPipeline=HRESULT(STDMETHODCALLTYPE*)(ID3D12Device*,const D3D12_GRAPHICS_PIPELINE_STATE_DESC*,REFIID,void**);
inline GraphicsPipeline graphics_pipeline=nullptr;
inline HRESULT STDMETHODCALLTYPE CreateGraphicsPipeline(ID3D12Device* device,const D3D12_GRAPHICS_PIPELINE_STATE_DESC* desc,REFIID iid,void** output) {
    const auto result=graphics_pipeline(device,desc,iid,output);
    if(SUCCEEDED(result) && output && *output)ngx_ui::Store(static_cast<ID3D12PipelineState*>(*output),ngx_ui::Describe(*desc));
    return result;
}
using Pipeline=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,ID3D12PipelineState*);
inline Pipeline pipeline=nullptr;
inline void STDMETHODCALLTYPE BindPipeline(ID3D12GraphicsCommandList* list,ID3D12PipelineState* state) {
    pipeline(list,state);std::scoped_lock lock(mutex);const auto contract=ngx_ui::Read(state);
    // Do not create new tracking entries for unrelated compute-only lists.
    // Existing target bindings must still lose a previously bound UI contract.
    auto found=recordings.find(list);
    if(found==recordings.end() && !(contract.known && (contract.draw.Overlay() || UiProbeEnabled())))return;
    auto& current=recordings[list];current.pipeline=state;current.pipeline_contract=contract;
}
using Rtv=void(STDMETHODCALLTYPE*)(ID3D12Device*,ID3D12Resource*,const D3D12_RENDER_TARGET_VIEW_DESC*,D3D12_CPU_DESCRIPTOR_HANDLE);
inline Rtv rtv=nullptr;
inline void STDMETHODCALLTYPE CreateRtv(ID3D12Device* device,ID3D12Resource* resource,const D3D12_RENDER_TARGET_VIEW_DESC* desc,D3D12_CPU_DESCRIPTOR_HANDLE view) {
    rtv(device,resource,desc,view);std::scoped_lock lock(mutex);rtvs[view.ptr]=resource;
}
using CopyViews=void(STDMETHODCALLTYPE*)(ID3D12Device*,UINT,const D3D12_CPU_DESCRIPTOR_HANDLE*,const UINT*,UINT,const D3D12_CPU_DESCRIPTOR_HANDLE*,const UINT*,D3D12_DESCRIPTOR_HEAP_TYPE);
inline CopyViews copy_views=nullptr;
inline void STDMETHODCALLTYPE CopyDescriptors(ID3D12Device* device,UINT destination_count,const D3D12_CPU_DESCRIPTOR_HANDLE* destinations,const UINT* destination_sizes,UINT source_count,const D3D12_CPU_DESCRIPTOR_HANDLE* sources,const UINT* source_sizes,D3D12_DESCRIPTOR_HEAP_TYPE type) {
    copy_views(device,destination_count,destinations,destination_sizes,source_count,sources,source_sizes,type);
    if(type!=D3D12_DESCRIPTOR_HEAP_TYPE_RTV)return;
    std::scoped_lock lock(mutex);std::vector<ID3D12Resource*> resources;
    for(UINT i=0;i<source_count;++i)for(UINT j=0;j<(source_sizes?source_sizes[i]:1);++j){const auto view=rtvs.find(sources[i].ptr+j*stride);resources.push_back(view==rtvs.end()?nullptr:view->second);}
    size_t index=0;for(UINT i=0;i<destination_count;++i)for(UINT j=0;j<(destination_sizes?destination_sizes[i]:1);++j)rtvs[destinations[i].ptr+j*stride]=resources.at(index++);
}
using CopySimple=void(STDMETHODCALLTYPE*)(ID3D12Device*,UINT,D3D12_CPU_DESCRIPTOR_HANDLE,D3D12_CPU_DESCRIPTOR_HANDLE,D3D12_DESCRIPTOR_HEAP_TYPE);
inline CopySimple copy_simple=nullptr;
inline void STDMETHODCALLTYPE CopyDescriptorsSimple(ID3D12Device* device,UINT count,D3D12_CPU_DESCRIPTOR_HANDLE destination,D3D12_CPU_DESCRIPTOR_HANDLE source,D3D12_DESCRIPTOR_HEAP_TYPE type) {
    copy_simple(device,count,destination,source,type);if(type!=D3D12_DESCRIPTOR_HEAP_TYPE_RTV)return;
    std::scoped_lock lock(mutex);std::vector<ID3D12Resource*> resources;
    for(UINT i=0;i<count;++i){const auto view=rtvs.find(source.ptr+i*stride);resources.push_back(view==rtvs.end()?nullptr:view->second);}
    for(UINT i=0;i<count;++i)rtvs[destination.ptr+i*stride]=resources[i];
}
using Bind=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,const D3D12_CPU_DESCRIPTOR_HANDLE*,BOOL,const D3D12_CPU_DESCRIPTOR_HANDLE*);
inline Bind bind=nullptr;
template<class View> inline void RecordTargets(ID3D12GraphicsCommandList* list,UINT count,SIZE_T depth,bool pass,View view) {
    auto& current=recordings[list];current.depth=depth;current.render_pass=pass;current.rtvs.clear();
    for(UINT i=0;i<count;++i)current.rtvs.push_back(view(i));
}
inline void STDMETHODCALLTYPE BindTargets(ID3D12GraphicsCommandList* list,UINT count,const D3D12_CPU_DESCRIPTOR_HANDLE* views,BOOL range,const D3D12_CPU_DESCRIPTOR_HANDLE* depth) {
    bind(list,count,views,range,depth);std::scoped_lock lock(mutex);
    RecordTargets(list,count,depth?depth->ptr:0,false,[&](UINT i){return range?views[0].ptr+i*stride:views[i].ptr;});
}
using BeginPass=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList4*,UINT,const D3D12_RENDER_PASS_RENDER_TARGET_DESC*,const D3D12_RENDER_PASS_DEPTH_STENCIL_DESC*,D3D12_RENDER_PASS_FLAGS);
inline BeginPass begin_pass=nullptr;
inline void STDMETHODCALLTYPE BeginRenderPass(ID3D12GraphicsCommandList4* list,UINT count,const D3D12_RENDER_PASS_RENDER_TARGET_DESC* targets,const D3D12_RENDER_PASS_DEPTH_STENCIL_DESC* depth,D3D12_RENDER_PASS_FLAGS flags) {
    begin_pass(list,count,targets,depth,flags);std::scoped_lock lock(mutex);
    RecordTargets(list,count,depth?depth->cpuDescriptor.ptr:0,true,[&](UINT i){return targets[i].cpuDescriptor.ptr;});
    for(UINT i=0;i<count;++i)if(targets[i].BeginningAccess.Type==D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR) {
        const auto view=rtvs.find(targets[i].cpuDescriptor.ptr);
        if(view!=rtvs.end() && view->second==target)Write(list,4,true);
    }
}
using EndPass=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList4*);
inline EndPass end_pass=nullptr;
inline void STDMETHODCALLTYPE EndRenderPass(ID3D12GraphicsCommandList4* list) {
    end_pass(list);std::scoped_lock lock(mutex);const auto found=recordings.find(list);
    if(found!=recordings.end()){found->second.rtvs.clear();found->second.depth=0;found->second.render_pass=false;}
}
template<class Emit> inline bool DrawUi(ID3D12GraphicsCommandList* list,bool indexed,unsigned instances,Emit emit) {
    auto* layer=ngx_ui::DrawLayer::active;if(!layer)return false;
    const auto found=recordings.find(list);if(found==recordings.end() || found->second.rtvs.size()!=1)return false;
    const auto& current=found->second;if(current.render_pass)return false; // OM rebinding is invalid inside a native render pass.
    const auto resource=rtvs.find(current.rtvs[0]);
    if(resource==rtvs.end() || !layer->Accepts(current.pipeline_contract,resource->second,indexed,instances))return false;
    // Emit exactly once into a same-format transparent target, then restore
    // the caller's original RTV/DSV binding. Scene-write evidence excludes UI.
    bind(list,1,&layer->target,FALSE,nullptr);emit();
    const D3D12_CPU_DESCRIPTOR_HANDLE color{current.rtvs[0]},depth{current.depth};
    bind(list,1,&color,FALSE,current.depth?&depth:nullptr);++layer->draws;return true;
}
using Draw=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,UINT,UINT,UINT);
inline Draw draw=nullptr;
inline void STDMETHODCALLTYPE DrawVertices(ID3D12GraphicsCommandList* list,UINT vertices,UINT instances,UINT start,UINT first) {
    std::scoped_lock lock(mutex);if(vertices && instances)ProbeDraw(list,false,vertices);
    if(!(vertices && instances && DrawUi(list,false,instances,[&]{draw(list,vertices,instances,start,first);}))) {draw(list,vertices,instances,start,first);if(vertices && instances)Write(list,1,RenderTarget(list));}
}
using DrawIndexed=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,UINT,UINT,INT,UINT);
inline DrawIndexed draw_indexed=nullptr;
inline void STDMETHODCALLTYPE DrawIndices(ID3D12GraphicsCommandList* list,UINT indices,UINT instances,UINT start,INT base,UINT first) {
    std::scoped_lock lock(mutex);if(indices && instances)ProbeDraw(list,true,indices);
    if(!(indices && instances && DrawUi(list,true,instances,[&]{draw_indexed(list,indices,instances,start,base,first);}))) {draw_indexed(list,indices,instances,start,base,first);if(indices && instances)Write(list,1,RenderTarget(list));}
}
using Dispatch=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,UINT,UINT);
inline Dispatch dispatch=nullptr;
inline void STDMETHODCALLTYPE DispatchCompute(ID3D12GraphicsCommandList* list,UINT x,UINT y,UINT z) {dispatch(list,x,y,z);if(x && y && z)Write(list,8,false);}
using Copy=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,ID3D12Resource*,ID3D12Resource*);
using CopyBuffer=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,ID3D12Resource*,UINT64,ID3D12Resource*,UINT64,UINT64);
inline CopyBuffer copy_buffer=nullptr;
inline void STDMETHODCALLTYPE CopyBufferRegion(ID3D12GraphicsCommandList* list,ID3D12Resource* destination,UINT64 destination_offset,ID3D12Resource* source,UINT64 source_offset,UINT64 bytes) {
    copy_buffer(list,destination,destination_offset,source,source_offset,bytes);
    ngx_observation_audit::Read(source,source_offset,bytes,_ReturnAddress());
}
inline Copy copy=nullptr;
inline void STDMETHODCALLTYPE CopyResource(ID3D12GraphicsCommandList* list,ID3D12Resource* destination,ID3D12Resource* source) {
    copy(list,destination,source);std::scoped_lock lock(mutex);Write(list,2,destination==target);
}
using CopyTexture=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,const D3D12_TEXTURE_COPY_LOCATION*,UINT,UINT,UINT,const D3D12_TEXTURE_COPY_LOCATION*,const D3D12_BOX*);
inline CopyTexture copy_texture=nullptr;
inline void STDMETHODCALLTYPE CopyTextureRegion(ID3D12GraphicsCommandList* list,const D3D12_TEXTURE_COPY_LOCATION* destination,UINT x,UINT y,UINT z,const D3D12_TEXTURE_COPY_LOCATION* source,const D3D12_BOX* box) {
    copy_texture(list,destination,x,y,z,source,box);std::scoped_lock lock(mutex);Write(list,2,destination->pResource==target);
}
using Clear=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,D3D12_CPU_DESCRIPTOR_HANDLE,const FLOAT*,UINT,const D3D12_RECT*);
inline Clear clear=nullptr;
inline void STDMETHODCALLTYPE ClearTarget(ID3D12GraphicsCommandList* list,D3D12_CPU_DESCRIPTOR_HANDLE view,const FLOAT* color,UINT count,const D3D12_RECT* rects) {
    clear(list,view,color,count,rects);std::scoped_lock lock(mutex);const auto resource=rtvs.find(view.ptr);Write(list,4,resource!=rtvs.end() && resource->second==target);
}
using Indirect=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,ID3D12CommandSignature*,UINT,ID3D12Resource*,UINT64,ID3D12Resource*,UINT64);
inline Indirect indirect=nullptr;
inline void STDMETHODCALLTYPE ExecuteIndirect(ID3D12GraphicsCommandList* list,ID3D12CommandSignature* signature,UINT count,ID3D12Resource* arguments,UINT64 offset,ID3D12Resource* counter,UINT64 counter_offset) {
    indirect(list,signature,count,arguments,offset,counter,counter_offset);if(count)Write(list,16,false);
}
using Meta=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList4*,ID3D12MetaCommand*,const void*,SIZE_T);
inline Meta meta=nullptr;
inline void STDMETHODCALLTYPE ExecuteMeta(ID3D12GraphicsCommandList4* list,ID3D12MetaCommand* command,const void* parameters,SIZE_T bytes) {meta(list,command,parameters,bytes);Write(list,32,false);}
using Execute=void(STDMETHODCALLTYPE*)(ID3D12CommandQueue*,UINT,ID3D12CommandList* const*);
inline Execute execute=nullptr;
inline void STDMETHODCALLTYPE Submit(ID3D12CommandQueue* queue,UINT count,ID3D12CommandList* const* lists) {
    twinmeleon::frame_timeline::Scope timeline("host_submit",count,reinterpret_cast<uint64_t>(queue));
    twmn_gpu_shutdown::Submitted(queue,count);
    {twinmeleon::frame_timeline::Scope driver("host_driver_submit",count,reinterpret_cast<uint64_t>(queue));execute(queue,count,lists);}
    std::scoped_lock lock(mutex);
    for(UINT i=0;i<count;++i){const auto found=recordings.find(static_cast<ID3D12GraphicsCommandList*>(lists[i]));if(found!=recordings.end() && found->second.epoch==epoch)submitted|=found->second.writes;}
}
inline void InstallNativeDevice(ID3D12Device* native) {
    twmn_native_entry::Batch("D3D12 device output observation",[&] {
    stride=native->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    Hook(native,10,reinterpret_cast<void*>(&CreateGraphicsPipeline),graphics_pipeline);
    Hook(native,20,reinterpret_cast<void*>(&CreateRtv),rtv);Hook(native,23,reinterpret_cast<void*>(&CopyDescriptors),copy_views);Hook(native,24,reinterpret_cast<void*>(&CopyDescriptorsSimple),copy_simple);
    });
}
inline void InstallNativeList(ID3D12GraphicsCommandList* list) {
    twmn_native_entry::Batch("D3D12 list output observation",[&] {
    Hook(list,25,reinterpret_cast<void*>(&BindPipeline),pipeline);
    if(ngx_observation_audit::Enabled())Hook(list,15,reinterpret_cast<void*>(&CopyBufferRegion),copy_buffer);
    Hook(list,10,reinterpret_cast<void*>(&ResetList),reset);Hook(list,12,reinterpret_cast<void*>(&DrawVertices),draw);Hook(list,13,reinterpret_cast<void*>(&DrawIndices),draw_indexed);
    Hook(list,14,reinterpret_cast<void*>(&DispatchCompute),dispatch);Hook(list,16,reinterpret_cast<void*>(&CopyTextureRegion),copy_texture);Hook(list,17,reinterpret_cast<void*>(&CopyResource),copy);
    Hook(list,46,reinterpret_cast<void*>(&BindTargets),bind);Hook(list,48,reinterpret_cast<void*>(&ClearTarget),clear);Hook(list,59,reinterpret_cast<void*>(&ExecuteIndirect),indirect);
    ComPtr<ID3D12GraphicsCommandList4> list4;if(SUCCEEDED(list->QueryInterface(IID_PPV_ARGS(&list4)))) {
        Hook(list4.Get(),68,reinterpret_cast<void*>(&BeginRenderPass),begin_pass);Hook(list4.Get(),69,reinterpret_cast<void*>(&EndRenderPass),end_pass);
        Hook(list4.Get(),71,reinterpret_cast<void*>(&ExecuteMeta),meta);
    }
    });
}
inline void InstallNativeQueue(ID3D12CommandQueue* queue) {twmn_native_entry::Batch("D3D12 queue output observation",[&]{twmn_gpu_shutdown::Observe(queue);Hook(queue,10,reinterpret_cast<void*>(&Submit),execute);});}
inline void ForgetQueue(reshade::api::command_queue* queue) {if(queue->get_device()->get_api()==reshade::api::device_api::d3d12)twmn_gpu_shutdown::Forget(reinterpret_cast<ID3D12CommandQueue*>(queue->get_native()));}
inline void InstallDevice(reshade::api::device* device) {if(device->get_api()!=reshade::api::device_api::d3d12)return;InstallNativeDevice(reinterpret_cast<ID3D12Device*>(device->get_native()));}
inline void InstallList(reshade::api::command_list* command) {if(command->get_device()->get_api()!=reshade::api::device_api::d3d12)return;InstallNativeList(reinterpret_cast<ID3D12GraphicsCommandList*>(command->get_native()));}
inline void InstallQueue(reshade::api::command_queue* queue) {if(queue->get_device()->get_api()!=reshade::api::device_api::d3d12)return;InstallNativeQueue(reinterpret_cast<ID3D12CommandQueue*>(queue->get_native()));}
inline void Begin(ID3D12Resource* resource,ID3D12GraphicsCommandList* contract_list=nullptr,ID3D12GraphicsCommandList* proxy=nullptr) {
    std::scoped_lock lock(mutex);++epoch;submitted=recorded_writes=0;cross_api_evaluation=false;target=resource;ngx=contract_list!=nullptr;ngx_list=contract_list;ngx_proxy_list=ngx?proxy:nullptr;recording=true;
}
// Include commands not yet submitted by the runtime's immediate list. Closing
// the window and reading this set are atomic with respect to command recording.
inline unsigned CloseRecording() {std::scoped_lock lock(mutex);recording=false;cross_api_evaluation=false;return recorded_writes|submitted;}
inline unsigned Completed() {std::scoped_lock lock(mutex);return submitted;}
}

#include "output_observation_d3d11.hpp"
#include "output_observation_d3d12_driver.hpp"
