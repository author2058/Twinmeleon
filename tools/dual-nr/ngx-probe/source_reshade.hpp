#pragma once
#include "source_d3d11.hpp"

// Native ReShade entry: the game has completed its scene; the installed host
// owns techniques, Present processing and any internal NGX calls itself.
namespace reshade_source {
using namespace ngx_host;
inline unsigned frames=0;
struct Inputs {
    reshade::api::resource color{},depth{};
    DXGI_FORMAT depth_format=DXGI_FORMAT_UNKNOWN;
    bool depth_declared=false;
};
inline Inputs Observe(reshade::api::effect_runtime* runtime,reshade::api::resource_view rtv={}) {
    auto* device=runtime->get_device(); Inputs result;
    result.color=rtv.handle?device->get_resource_from_view(rtv):runtime->get_current_back_buffer();
    // An owned FX declaration exposes only ReShade's public DEPTH semantic.
    // No plugin texture names, private state or guessed game resources are used.
    const auto variable=runtime->find_texture_variable("TwinmeleonResources.addonfx","TwinmeleonDepth");
    result.depth_declared=variable.handle!=0;
    if(variable.handle) {
        reshade::api::resource_view view{},srgb{}; runtime->get_texture_binding(variable,&view,&srgb);
        if(view.handle) {result.depth=device->get_resource_from_view(view);result.depth_format=static_cast<DXGI_FORMAT>(device->get_resource_view_desc(view).format);}
    }
    return result;
}
inline bool ShapeChanged(const continuation::Segment& segment,unsigned stage=present_stage) {
    if(!ngx_source::session)return false;
    if(ngx_source::staged_transport)return ngx_source::session->ShapeChanged(segment,stage);
    const auto& shared=*ngx_source::session->shared;
    const auto output=segment.inputs[3]->GetDesc();
    if(output.Width!=shared.output.Width || output.Height!=shared.output.Height || output.Format!=shared.output.Format)return true;
    for(unsigned i=0;i<3;++i) {
        const bool present=segment.inputs[i]!=nullptr,previous=shared.inputs[i].Dimension!=D3D12_RESOURCE_DIMENSION_UNKNOWN;
        if(present!=previous)return true;
        if(present) {const auto desc=segment.inputs[i]->GetDesc();if(desc.Width!=shared.inputs[i].Width || desc.Height!=shared.inputs[i].Height || (i!=1 && desc.Format!=shared.inputs[i].Format))return true;}
    }
    return false;
}
inline continuation::Segment Bind(reshade::api::effect_runtime* runtime,const Inputs& input) {
    continuation::Segment segment;
    if(runtime->get_device()->get_api()==reshade::api::device_api::d3d12) {
        segment.inputs[0]=reinterpret_cast<ID3D12Resource*>(input.color.handle);
        segment.inputs[1]=reinterpret_cast<ID3D12Resource*>(input.depth.handle);
        segment.inputs[3]=segment.inputs[0];
    } else {
        auto* context=reinterpret_cast<ID3D11DeviceContext*>(runtime->get_command_queue()->get_immediate_command_list()->get_native());
        if(!ngx_source11::bridge)ngx_source11::bridge=std::make_unique<ngx_source11::Bridge>(context,reinterpret_cast<ID3D11Resource*>(input.color.handle));
        auto& bridge=*ngx_source11::bridge;
        segment.inputs[0]=bridge.Bind(reinterpret_cast<ID3D11Resource*>(input.color.handle));
        if(input.depth.handle)segment.inputs[1]=bridge.Bind(reinterpret_cast<ID3D11Resource*>(input.depth.handle),true,input.depth_format);
        segment.inputs[3]=segment.inputs[0];
    }
    return segment;
}
inline void Process(reshade::api::effect_runtime* runtime,const Inputs& input,continuation::Segment segment,
                    unsigned stage=present_stage,reshade::api::resource_usage color_state=reshade::api::resource_usage::render_target,
                    const char* boundary="reshade_begin_effects",
                    const twinmeleon::downstream_replay::boundary_frame* independent=nullptr,bool independent_bootstrap=false,bool source_effects=false,
                    ID3D12CommandQueue* application_queue=nullptr,unsigned long long scene_frame=0) {
    segment.evaluation=++frames;
    auto* api_queue=runtime->get_command_queue();if(!application_queue)api_queue->flush_immediate_command_list();
    ID3D12CommandQueue* queue=nullptr;
    if(runtime->get_device()->get_api()==reshade::api::device_api::d3d12) {
        queue=application_queue?application_queue:reinterpret_cast<ID3D12CommandQueue*>(api_queue->get_native());
        continuation::InitialState(segment.inputs[0].Get(),color_state==reshade::api::resource_usage::present?D3D12_RESOURCE_STATE_PRESENT:D3D12_RESOURCE_STATE_RENDER_TARGET);
        if(segment.inputs[1])continuation::InitialState(segment.inputs[1].Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    } else {
        queue=ngx_source11::bridge->queue.Get();
    }
    if(stage==present_stage && ngx_source::staged_transport && ngx_source::session)
        ngx_source::session->BeginScene();
    ngx_source::FrameParameters parameters;parameters.input_stage=stage;parameters.scene_frame=scene_frame;
    if(independent)parameters.independent_scene=*independent;
    parameters.independent_bootstrap=independent_bootstrap;
    parameters.independent_layout=independent || independent_bootstrap;
    parameters.source_effects=source_effects;
    const auto desc=segment.inputs[0]->GetDesc(); parameters.width=static_cast<unsigned>(desc.Width);parameters.height=desc.Height;
    parameters.depth_read_format=input.depth_format;
    // Effects hosts read no NGX parameters. Keep the shared transport envelope,
    // while explicitly describing absent MV rather than manufacturing a guide.
    ngx_source::frames[segment.evaluation]=std::move(parameters);
    if(!ngx_source::AcceptInput(queue,segment,stage,ngx_source11::Execute)){ngx_source::frames.erase(segment.evaluation);return;}
    if(runtime->get_device()->get_api()==reshade::api::device_api::d3d11) {
        auto& bridge=*ngx_source11::bridge;
        bridge.CopyInput(bridge.resources.at(reinterpret_cast<ID3D11Resource*>(input.color.handle)));
        if(input.depth.handle)bridge.CopyInput(bridge.resources.at(reinterpret_cast<ID3D11Resource*>(input.depth.handle)));
        bridge.Before12();
    }
    ngx_source::session->CaptureInputs(queue,segment);
    if(!ngx_source::session->pending)return;
    ngx_source::session->Boundary(queue,segment);
    if(runtime->get_device()->get_api()==reshade::api::device_api::d3d11) {
        auto& bridge=*ngx_source11::bridge;bridge.After12();
        const auto& color=bridge.resources.at(reinterpret_cast<ID3D11Resource*>(input.color.handle));
        bridge.context->CopyResource(color.original.Get(),color.imported.Get());
        bridge.Before12(); WaitFence(bridge.to12.Get(),bridge.input_value,ngx_source::session->gpu_event,ngx_source::deadline);
    }
    if(twmn_diagnostics::Detailed()) continuation::report("late_frame",",\"generation\":"+std::to_string(ngx_host::transport_generation)+",\"evaluation\":"+std::to_string(ngx_source::session->completed)+",\"source_sequence\":"+std::to_string(segment.evaluation)+",\"input_stage\":"+std::to_string(stage)+",\"source_api\":\""+(runtime->get_device()->get_api()==reshade::api::device_api::d3d11?"D3D11":"D3D12")+"\",\"boundary\":\""+boundary+"\",\"game_color\":"+std::to_string(input.color.handle)+",\"depth_declared\":"+(input.depth_declared?"true":"false")+",\"depth\":"+std::to_string(input.depth.handle)+",\"depth_read_format\":"+std::to_string(input.depth_format)+",\"motion_supplied\":false,\"width\":"+std::to_string(desc.Width)+",\"height\":"+std::to_string(desc.Height));
}
}
