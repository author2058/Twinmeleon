#include "d3d11_jitter_source.hpp"
#include "jitter_constant_shader.hpp"
#include "../discovery/d3d11_shader_identity.hpp"
#include <d3dcompiler.h>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <bit>

namespace twinmeleon
{
namespace
{
using Microsoft::WRL::ComPtr;
void get_buffers(ID3D11DeviceContext *context, UINT stage,
    ID3D11Buffer **buffers, UINT *first, UINT *counts)
{
    ComPtr<ID3D11DeviceContext1> extended;
    context->QueryInterface(IID_PPV_ARGS(&extended));
    // This is an actual DX11 binding difference: Context1 supports sliced
    // constant-buffer ranges. Dropping first/count would read the wrong float.
    if (extended)
    {
        switch (stage)
        {
        case 0: extended->VSGetConstantBuffers1(0,14,buffers,first,counts); break;
        case 1: extended->PSGetConstantBuffers1(0,14,buffers,first,counts); break;
        case 2: extended->CSGetConstantBuffers1(0,14,buffers,first,counts); break;
        case 3: extended->HSGetConstantBuffers1(0,14,buffers,first,counts); break;
        case 4: extended->DSGetConstantBuffers1(0,14,buffers,first,counts); break;
        case 5: extended->GSGetConstantBuffers1(0,14,buffers,first,counts); break;
        }
    }
    else
    {
        switch (stage)
        {
        case 0: context->VSGetConstantBuffers(0,14,buffers); break;
        case 1: context->PSGetConstantBuffers(0,14,buffers); break;
        case 2: context->CSGetConstantBuffers(0,14,buffers); break;
        case 3: context->HSGetConstantBuffers(0,14,buffers); break;
        case 4: context->DSGetConstantBuffers(0,14,buffers); break;
        case 5: context->GSGetConstantBuffers(0,14,buffers); break;
        }
        for (UINT i=0;i<14;++i) { first[i]=0; counts[i]=4096; }
    }
}
std::uint64_t bound_shader_identity(ID3D11DeviceContext *context, UINT stage)
{
    // DX11 exposes shader objects through stage-specific getters. The identity
    // itself is the same bytecode fingerprint already recorded by discovery.
    ID3D11DeviceChild *raw=nullptr;
    switch(stage)
    {
    case 0: context->VSGetShader(reinterpret_cast<ID3D11VertexShader **>(&raw),nullptr,nullptr); break;
    case 1: context->PSGetShader(reinterpret_cast<ID3D11PixelShader **>(&raw),nullptr,nullptr); break;
    case 2: context->CSGetShader(reinterpret_cast<ID3D11ComputeShader **>(&raw),nullptr,nullptr); break;
    case 3: context->HSGetShader(reinterpret_cast<ID3D11HullShader **>(&raw),nullptr,nullptr); break;
    case 4: context->DSGetShader(reinterpret_cast<ID3D11DomainShader **>(&raw),nullptr,nullptr); break;
    case 5: context->GSGetShader(reinterpret_cast<ID3D11GeometryShader **>(&raw),nullptr,nullptr); break;
    }
    ComPtr<ID3D11DeviceChild> shader; shader.Attach(raw);
    std::uint64_t identity=0; UINT size=sizeof(identity);
    if(shader) shader->GetPrivateData(d3d11_shader_identity_guid,&size,&identity);
    return identity;
}
HRESULT compile(ID3D11Device *device, const char *entry, ComPtr<ID3D11ComputeShader> &shader)
{
    ComPtr<ID3DBlob> code, errors;
    const auto hr = D3DCompile(jitter_constant_shader, std::strlen(jitter_constant_shader),
        "Twinmeleon game-constant jitter", nullptr,nullptr,entry,"cs_5_0",
        D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&errors);
    if (FAILED(hr))
    {
        if(errors) OutputDebugStringA(static_cast<const char *>(errors->GetBufferPointer()));
        return hr;
    }
    return device->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&shader);
}
}

bool d3d11_jitter_source::initialize(ID3D11DeviceContext *context)
{
    if(device_ && commands_ && shader_constants_ && sampler_ && result_) return true;
    if(!preparation_.valid())
    {
        Ptr<ID3D11Device> device; context->GetDevice(&device);
        preparation_=std::async(std::launch::async,[device]() {
            auto worker=std::make_unique<d3d11_jitter_source>();
            worker->initialize_device(device.Get()); return worker;
        });
        status_="Constant jitter: preparing GPU resources in background; zero until ready.";
    }
    if(preparation_.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return false;
    auto prepared=preparation_.get();
    if(!prepared->commands_ || !prepared->result_)
    { status_=prepared->status_; phase_=phase::failed; return false; }
    device_=std::move(prepared->device_); commands_=std::move(prepared->commands_);
    score_shader_=std::move(prepared->score_shader_); extract_shader_=std::move(prepared->extract_shader_);
    shader_constants_=std::move(prepared->shader_constants_); sampler_=std::move(prepared->sampler_);
    result_=std::move(prepared->result_); result_view_=std::move(prepared->result_view_);
    status_="Constant jitter: sampling actual constants; zero until ready.";
    return true;
}
bool d3d11_jitter_source::initialize_device(ID3D11Device *device)
{
    device_=device;
    HRESULT hr=compile(device_.Get(),"score_constants",score_shader_);
    if(SUCCEEDED(hr)) hr=compile(device_.Get(),"extract_constant",extract_shader_);
    if(SUCCEEDED(hr)) hr=device_->CreateDeferredContext(0,&commands_);
    if(FAILED(hr)) { fail("shader/deferred context creation",hr); device_.Reset(); return false; }
    D3D11_BUFFER_DESC constants={}; constants.ByteWidth=32;
    constants.Usage=D3D11_USAGE_DYNAMIC; constants.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    constants.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
    hr=device_->CreateBuffer(&constants,nullptr,&shader_constants_);
    if(FAILED(hr)) { fail("settings buffer",hr); return false; }
    D3D11_SAMPLER_DESC sampler={}; sampler.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.MaxLOD=D3D11_FLOAT32_MAX;
    hr=device_->CreateSamplerState(&sampler,&sampler_);
    if(FAILED(hr)) { fail("sampler",hr); return false; }
    return make_buffer(16,4,result_,nullptr,&result_view_);
}
bool d3d11_jitter_source::make_buffer(UINT bytes, UINT stride, Ptr<ID3D11Buffer> &buffer,
    Ptr<ID3D11ShaderResourceView> *srv, Ptr<ID3D11UnorderedAccessView> *uav)
{
    D3D11_BUFFER_DESC desc={}; desc.ByteWidth=bytes; desc.Usage=D3D11_USAGE_DEFAULT;
    desc.BindFlags=(srv?D3D11_BIND_SHADER_RESOURCE:0)|(uav?D3D11_BIND_UNORDERED_ACCESS:0);
    desc.MiscFlags=stride?D3D11_RESOURCE_MISC_BUFFER_STRUCTURED:D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
    desc.StructureByteStride=stride;
    auto hr=device_->CreateBuffer(&desc,nullptr,&buffer);
    if(SUCCEEDED(hr) && srv)
    {
        D3D11_SHADER_RESOURCE_VIEW_DESC view={}; view.Format=stride?DXGI_FORMAT_UNKNOWN:DXGI_FORMAT_R32_TYPELESS;
        view.ViewDimension=D3D11_SRV_DIMENSION_BUFFEREX;
        view.BufferEx.NumElements=bytes/(stride?stride:4);
        view.BufferEx.Flags=stride?0:D3D11_BUFFEREX_SRV_FLAG_RAW;
        hr=device_->CreateShaderResourceView(buffer.Get(),&view,srv->ReleaseAndGetAddressOf());
    }
    if(SUCCEEDED(hr) && uav)
    {
        D3D11_UNORDERED_ACCESS_VIEW_DESC view={}; view.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;
        view.Format=stride?DXGI_FORMAT_UNKNOWN:DXGI_FORMAT_R32_TYPELESS;
        view.Buffer.NumElements=bytes/(stride?stride:4);
        view.Buffer.Flags=stride?0:D3D11_BUFFER_UAV_FLAG_RAW;
        hr=device_->CreateUnorderedAccessView(buffer.Get(),&view,uav->ReleaseAndGetAddressOf());
    }
    if(FAILED(hr)) { fail("GPU buffer/view",hr); return false; }
    return true;
}
bool d3d11_jitter_source::make_readback(UINT bytes, readback &target)
{
    D3D11_BUFFER_DESC desc={}; desc.ByteWidth=bytes; desc.Usage=D3D11_USAGE_STAGING;
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    auto hr=device_->CreateBuffer(&desc,nullptr,&target.buffer);
    D3D11_QUERY_DESC query={D3D11_QUERY_EVENT,0};
    if(SUCCEEDED(hr)) hr=device_->CreateQuery(&query,&target.query);
    if(FAILED(hr)) { fail("metadata readback",hr); return false; }
    return true;
}
bool d3d11_jitter_source::poll_readback(ID3D11DeviceContext *context,
    readback &target, std::vector<std::byte> &data)
{
    if(!target.pending) return false;
    const auto ready=context->GetData(target.query.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH);
    if(ready==S_FALSE) return false; // Observed GPU pending, not an exception or a retry loop.
    if(FAILED(ready)) { fail("metadata query",ready); return false; }
    D3D11_MAPPED_SUBRESOURCE mapped={};
    const auto hr=context->Map(target.buffer.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&mapped);
    if(FAILED(hr)) { fail("completed metadata map",hr); return false; }
    D3D11_BUFFER_DESC desc={}; target.buffer->GetDesc(&desc);
    data.resize(desc.ByteWidth); std::memcpy(data.data(),mapped.pData,data.size());
    context->Unmap(target.buffer.Get(),0); target.pending=false;
    return true;
}
void d3d11_jitter_source::set_preset(const std::wstring &path)
{
    reset_calibration(path);
    history_frame_=UINT64_MAX; history_start_frame_=0; history_frozen_=false;
    vector_read_={}; vector_samples_=0;
}
bool d3d11_jitter_source::request_calibration()
{
    if(!arm_calibration()) return false;
    history_frame_=UINT64_MAX; history_start_frame_=0; history_frozen_=false;
    sample_reads_={}; score_read_={}; vector_read_={}; vector_samples_=0;
    candidate_buffer_.Reset(); scores_.Reset(); previous_image_.Reset();
    return true;
}
void d3d11_jitter_source::snapshot_at_a(ID3D11DeviceContext *context, std::uint64_t frame)
{
    if(!wants_observations()) { snapshot_valid_=result_valid_=false; return; }
    if(input_checkpoint_)
    {
        // Only this frame's GPU snapshot from the selected candidate is valid.
        // A ClearState notification must not erase it or reuse last frame's CB.
        snapshot_valid_=snapshot_valid_ && snapshot_frame_==frame;
        result_valid_=false;
        return;
    }
    snapshot_constants(context,frame);
}
void d3d11_jitter_source::snapshot_at_input(std::uint64_t frame)
{
    if(!wants_observations() || !input_checkpoint_) return;
    // Freeze the current candidate's pre-A observations. Later effect/upload
    // commands cannot overwrite the constants that produced this input image.
    history_frozen_=true;
    snapshot_frame_=frame;
    snapshot_valid_=frame>=history_start_frame_ && history_frame_==frame && !bindings_.empty();
    result_valid_=false;
}
void d3d11_jitter_source::observe_constant_binding(ID3D11DeviceContext *context,
    std::uint64_t frame, UINT stage, UINT slot, ID3D11Buffer *buffer,
    std::uint64_t offset, std::uint64_t bytes)
{
    if(!input_checkpoint_ || !wants_observations() || !buffer ||
        stage>=6 || slot>=14 || frame<history_start_frame_ || !initialize(context)) return;
    if(history_frame_!=frame)
    {
        history_frame_=frame; history_frozen_=false; snapshot_valid_=result_valid_=false;
        if(phase_==phase::ready) bindings_.clear();
        const UINT total=phase_==phase::ready?16:calibration_bytes;
        if(packed_bytes_!=total)
        {
            if(!make_buffer(total,0,current_,&current_view_,&current_uav_) ||
                !make_buffer(total,0,previous_,&previous_view_,nullptr)) return;
            packed_bytes_=total; previous_valid_=false;
        }
        if(phase_!=phase::ready)
        {
            const UINT missing[4]={0x7fc00000,0x7fc00000,0x7fc00000,0x7fc00000};
            context->ClearUnorderedAccessViewUint(current_uav_.Get(),missing);
        }
    }
    if(history_frozen_) return;
    D3D11_BUFFER_DESC desc={}; buffer->GetDesc(&desc);
    if(offset>=desc.ByteWidth) return;
    const UINT visible=static_cast<UINT>(std::min<std::uint64_t>(bytes,desc.ByteWidth-offset));
    if(visible<8) return;
    const auto identity=bound_shader_identity(context,stage);
    UINT source_offset=static_cast<UINT>(offset), destination=0, copy_bytes=visible;
    if(phase_==phase::ready)
    {
        const auto &c=rule_.candidate;
        if(stage!=c.binding.stage || slot!=c.binding.slot || visible!=c.binding.bytes ||
            identity!=c.binding.shader_identity || c.byte_offset+8>visible) return;
        source_offset+=c.byte_offset; copy_bytes=8;
        // Only a matching current-frame observation authorizes online decoding.
        bindings_={c.binding};
    }
    else
    {
        auto found=std::find_if(bindings_.begin(),bindings_.end(),[&](const auto &b) {
            return b.stage==stage && b.slot==slot && b.bytes==visible && b.shader_identity==identity;
        });
        if(found==bindings_.end())
        {
            destination=bindings_.empty()?0:bindings_.back().packed_byte+bindings_.back().bytes;
            if(visible>calibration_bytes-destination)
            { fail("observed constant catalogue exceeds snapshot storage",E_OUTOFMEMORY); return; }
            bindings_.push_back({stage,slot,source_offset,visible,destination,identity});
        }
        else destination=found->packed_byte;
    }
    D3D11_BOX box={source_offset,0,0,source_offset+copy_bytes,1,1};
    context->CopySubresourceRegion(current_.Get(),0,destination,0,0,buffer,0,&box);
}
void d3d11_jitter_source::snapshot_constants(ID3D11DeviceContext *context, std::uint64_t frame)
{
    snapshot_valid_=result_valid_=false; snapshot_frame_=frame;
    if(!wants_observations() || !initialize(context)) return;
    std::vector<jitter_constant_binding> layout;
    std::vector<Ptr<ID3D11Buffer>> sources;
    UINT bound_count=0;
    std::ostringstream rejected_ranges;
    UINT total=phase_==phase::ready?16:calibration_bytes;
    for(UINT stage=0;stage<6;++stage)
    {
        if(phase_==phase::ready && stage!=rule_.candidate.binding.stage) continue;
        std::array<ID3D11Buffer *,14> buffers={}; std::array<UINT,14> first={},counts={};
        get_buffers(context,stage,buffers.data(),first.data(),counts.data());
        for(UINT slot=0;slot<14;++slot)
        {
            Ptr<ID3D11Buffer> source; source.Attach(buffers[slot]);
            if(!source) continue;
            ++bound_count;
            if(phase_==phase::ready && (stage!=rule_.candidate.binding.stage || slot!=rule_.candidate.binding.slot)) continue;
            D3D11_BUFFER_DESC desc={}; source->GetDesc(&desc);
            const UINT first_byte=first[slot]*16;
            const UINT bytes=first_byte<desc.ByteWidth?std::min(counts[slot]*16,desc.ByteWidth-first_byte):0;
            if(bytes<8)
            {
                rejected_ranges<<" stage="<<stage<<" slot="<<slot<<" first="<<first[slot]
                    <<" count="<<counts[slot]<<" ByteWidth="<<desc.ByteWidth;
                continue;
            }
            if(phase_==phase::ready)
            {
                const auto &c=rule_.candidate;
                // A changed binding is missing evidence, not a reason to apply
                // last frame's value. Each pair starts with result_valid=false.
                if(bytes!=c.binding.bytes || c.byte_offset+8>bytes)
                { status_="Constant jitter binding changed; zero until recalibrated."; return; }
                layout.push_back({stage,slot,first_byte+c.byte_offset,8,0});
                sources.push_back(source);
            }
            else
            {
                // A logical slot has a fixed address in our snapshot. Other
                // slots appearing/disappearing cannot move this variable.
                layout.push_back({stage,slot,first_byte,bytes,(stage*14+slot)*slot_bytes});
                sources.push_back(source);
            }
        }
    }
    if(layout.empty())
    {
        if(phase_==phase::sampling && bound_count==0 && !input_checkpoint_)
        {
            input_checkpoint_=true;
            // Observation started midway through this frame, after the scene
            // constants disappeared. Do not treat that partial frame as one of
            // the three full constant samples and reject all earlier variables.
            history_start_frame_=frame+1;
            bindings_.clear();
            status_="Constant jitter: A has no CB bindings; observe earlier shader bindings next frame (image A unchanged).";
            return;
        }
        if(busy()) phase_=phase::idle;
        status_="Constant jitter: no readable constant ranges at A; bound="+
            std::to_string(bound_count)+rejected_ranges.str()+"; zero compensation.";
        return;
    }
    if(packed_bytes_!=total)
    {
        if(!make_buffer(total,0,current_,&current_view_,&current_uav_) ||
            !make_buffer(total,0,previous_,&previous_view_,nullptr)) return;
        packed_bytes_=total; previous_valid_=false;
    }
    if(phase_!=phase::ready)
    {
        bindings_=layout;
        // Missing/out-of-range fields are explicitly NaN, not stale bytes or
        // fabricated zero-valued constants. Each candidate independently has
        // to be present in all three metadata frames and all scoring frames.
        const UINT missing[4]={0x7fc00000,0x7fc00000,0x7fc00000,0x7fc00000};
        context->ClearUnorderedAccessViewUint(current_uav_.Get(),missing);
    }
    for(std::size_t i=0;i<layout.size();++i)
    {
        const auto &b=layout[i]; D3D11_BOX box={b.first_byte,0,0,b.first_byte+b.bytes,1,1};
        context->CopySubresourceRegion(current_.Get(),0,b.packed_byte,0,0,sources[i].Get(),0,&box);
    }
    snapshot_valid_=true;
}
bool d3d11_jitter_source::update_shader_constants(ID3D11DeviceContext *context,
    const std::array<UINT,8> &values)
{
    D3D11_MAPPED_SUBRESOURCE mapped={};
    const auto hr=context->Map(shader_constants_.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&mapped);
    if(FAILED(hr)) { fail("shader settings map",hr); return false; }
    std::memcpy(mapped.pData,values.data(),sizeof(values)); context->Unmap(shader_constants_.Get(),0);
    ID3D11Buffer *buffer=shader_constants_.Get(); context->CSSetConstantBuffers(0,1,&buffer);
    return true;
}
void d3d11_jitter_source::evaluate_pair(ID3D11DeviceContext *context,
    ID3D11ShaderResourceView *a, UINT width, UINT height, temporal_jitter_compensation_mode mode)
{
    poll_calibration();
    if(!enabled()) { result_valid_=false; return; }
    if(mode==temporal_jitter_compensation_mode::zero && !busy()) { result_valid_=false; return; }
    // Retirement depends on the already submitted GPU query, not a fresh A
    // snapshot. Sampling is intentionally stopped while these scores retire.
    if(phase_==phase::retiring)
    {
        std::vector<std::byte> data;
        if(poll_readback(context,score_read_,data))
        {
            std::vector<jitter_temporal_score> scores(data.size()/sizeof(jitter_temporal_score));
            std::memcpy(scores.data(),data.data(),data.size()); queue_finish(scores);
        }
        return;
    }
    if(!snapshot_valid_) return;
    if(phase_==phase::ready)
    {
        const auto scale=jitter_decode_scale(rule_.candidate.encoding,width,height);
        const bool automatic=mode==temporal_jitter_compensation_mode::automatic;
        if(!update_shader_constants(commands_.Get(),{width,height,0,0,
            std::bit_cast<UINT>(scale[0]),std::bit_cast<UINT>(scale[1]),
            automatic&&rule_.flip_x?1U:0U,automatic&&rule_.flip_y?1U:0U})) return;
        ID3D11ShaderResourceView *source=current_view_.Get();
        ID3D11UnorderedAccessView *views[]={nullptr,result_view_.Get()};
        commands_->CSSetShaderResources(2,1,&source); commands_->CSSetUnorderedAccessViews(0,2,views,nullptr);
        commands_->CSSetShader(extract_shader_.Get(),nullptr,0); commands_->Dispatch(1,1,1);
        ComPtr<ID3D11CommandList> list; const auto hr=commands_->FinishCommandList(FALSE,&list);
        if(FAILED(hr)) { fail("extraction list",hr); return; }
        context->ExecuteCommandList(list.Get(),TRUE); result_valid_=true;
        if(automatic) observe_online_vector(context);
        return;
    }
    if(!busy() || evaluated_frame_==snapshot_frame_) return;
    evaluated_frame_=snapshot_frame_;
    if(width_!=width || height_!=height)
    {
        if(phase_!=phase::sampling || sample_count_!=0)
        { fail("A dimensions changed during calibration",E_INVALIDARG); return; }
        width_=width; height_=height; previous_valid_=false;
    }
    if(phase_==phase::sampling)
    {
        for(UINT i=0;i<3;++i)
            if(sample_reads_[i].pending && poll_readback(context,sample_reads_[i],snapshots_[i])) ++sample_count_;
        if(phase_==phase::failed) return;
        for(UINT i=0;i<3;++i)
            if(snapshots_[i].empty() && !sample_reads_[i].pending)
            {
                if(!make_readback(packed_bytes_,sample_reads_[i])) return;
                context->CopyResource(sample_reads_[i].buffer.Get(),current_.Get());
                sample_frames_[i]=snapshot_frame_;
                context->End(sample_reads_[i].query.Get()); sample_reads_[i].pending=true;
                break;
            }
        if(sample_count_!=3) return;
        queue_discovery(width,height);
        return;
    }
    if(phase_==phase::scoring && !candidate_buffer_)
    {
        if(candidates_.empty()) return;
        struct gpu_candidate { UINT offset; float scale_x,scale_y; UINT reserved; };
        std::vector<gpu_candidate> gpu;
        for(const auto &c:candidates_) gpu.push_back({c.binding.packed_byte+c.byte_offset,c.scale_x,c.scale_y,0});
        const UINT bytes=static_cast<UINT>(gpu.size()*sizeof(gpu_candidate));
        if(!make_buffer(bytes,16,candidate_buffer_,&candidates_view_,nullptr) ||
            !make_buffer(static_cast<UINT>((gpu.size()*4+1)*16),16,scores_,nullptr,&scores_view_)) return;
        context->UpdateSubresource(candidate_buffer_.Get(),0,nullptr,gpu.data(),0,0);
        const UINT clear[4]={}; context->ClearUnorderedAccessViewUint(scores_view_.Get(),clear);
        ComPtr<ID3D11Resource> resource; a->GetResource(&resource);
        ComPtr<ID3D11Texture2D> texture; const auto query=resource.As(&texture);
        if(FAILED(query)) { fail("A texture",query); return; }
        D3D11_TEXTURE2D_DESC desc={}; texture->GetDesc(&desc);
        desc.Usage=D3D11_USAGE_DEFAULT; desc.CPUAccessFlags=0; desc.MiscFlags=0; desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        auto hr=device_->CreateTexture2D(&desc,nullptr,&previous_image_);
        if(SUCCEEDED(hr)) hr=device_->CreateShaderResourceView(previous_image_.Get(),nullptr,&previous_image_view_);
        if(FAILED(hr)) { fail("previous A GPU snapshot",hr); return; }
        phase_=phase::scoring; previous_valid_=false;
    }
    if(phase_!=phase::scoring) return;
    if(previous_valid_)
    {
        ID3D11ShaderResourceView *sources[]={a,previous_image_view_.Get(),current_view_.Get(),previous_view_.Get(),candidates_view_.Get()};
        ID3D11UnorderedAccessView *uav=scores_view_.Get(); ID3D11SamplerState *sampler=sampler_.Get();
        commands_->CSSetShaderResources(0,5,sources); commands_->CSSetUnorderedAccessViews(0,1,&uav,nullptr);
        commands_->CSSetSamplers(0,1,&sampler); commands_->CSSetShader(score_shader_.Get(),nullptr,0);
        const UINT variants=static_cast<UINT>(candidates_.size()*4+1);
        for(UINT base=0;base<variants;base+=65535)
        {
            if(!update_shader_constants(commands_.Get(),{width,height,variants,base,0,0,0,0})) return;
            commands_->Dispatch(1,1,std::min(variants-base,65535U));
        }
        ComPtr<ID3D11CommandList> list; const auto hr=commands_->FinishCommandList(FALSE,&list);
        if(FAILED(hr)) { fail("temporal scoring list",hr); return; }
        context->ExecuteCommandList(list.Get(),TRUE); ++scored_frames_;
    }
    ComPtr<ID3D11Resource> a_resource; a->GetResource(&a_resource);
    context->CopyResource(previous_image_.Get(),a_resource.Get());
    context->CopyResource(previous_.Get(),current_.Get()); previous_valid_=true;
    status_="Constant jitter: "+std::to_string(candidates_.size())+" variables x 4 signs; temporal frames "+
        std::to_string(scored_frames_)+"/"+std::to_string(calibration_frames)+"; keep camera still.";
    if(scored_frames_==calibration_frames)
    {
        D3D11_BUFFER_DESC desc={}; scores_->GetDesc(&desc);
        if(!make_readback(desc.ByteWidth,score_read_)) return;
        context->CopyResource(score_read_.buffer.Get(),scores_.Get());
        context->End(score_read_.query.Get()); score_read_.pending=true; phase_=phase::retiring;
        status_="Constant jitter: waiting for scalar GPU scores (no image readback).";
    }
}
void d3d11_jitter_source::observe_online_vector(ID3D11DeviceContext *context)
{
    // Bounded diagnosis of the actual online extractor, not the calibration
    // sample or a CPU image readback. Never wait for the GPU from this path.
    if(vector_read_.pending)
    {
        std::vector<std::byte> data;
        if(poll_readback(context,vector_read_,data))
        {
            std::array<UINT,4> value={}; std::memcpy(value.data(),data.data(),sizeof(value));
            char text[240];
            sprintf_s(text,"Constant jitter LIVE Automatic: input_pixel=(%.9g,%.9g), valid=%u, sample=%u/8; actual online GPU vector.",
                std::bit_cast<float>(value[0]),std::bit_cast<float>(value[1]),value[2],++vector_samples_);
            status_=text;
        }
        if(phase_==phase::failed) return;
    }
    if(vector_samples_>=8 || vector_read_.pending) return;
    if(!vector_read_.buffer && !make_readback(16,vector_read_)) return;
    context->CopyResource(vector_read_.buffer.Get(),result_.Get());
    context->End(vector_read_.query.Get()); vector_read_.pending=true;
}
} // namespace twinmeleon
