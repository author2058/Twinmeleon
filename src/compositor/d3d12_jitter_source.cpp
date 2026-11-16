#include "d3d12_jitter_source.hpp"
#include "jitter_constant_shader.hpp"
#include "graphics_surface_helpers.hpp"
#include <d3dcompiler.h>
#include <bit>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace twinmeleon
{
std::string d3d12_jitter_source::diagnostics() const
{
    std::ostringstream costs;
    costs << "; calibration_work[buffers=" << cost_.buffers << ",buffer_bytes=" << cost_.buffer_bytes
        << ",snapshot_jobs=" << cost_.snapshot_jobs << ",cb_copies=" << cost_.cb_copies
        << ",cb_bytes=" << cost_.cb_bytes << ",root_uploads=" << cost_.root_uploads << "]";
    const auto append=[&](const char *name,const cpu_cost &value) {
        costs << " " << name << "[n=" << value.calls << ",sum_ms=" << value.ns/1000000.0
            << ",max_ms=" << value.maximum_ns/1000000.0 << "]";
    };
    append("cb",cost_.cb); append("roots",cost_.roots); append("allocation",cost_.allocation);
    append("initialization",cost_.initialization); append("poll",cost_.poll);
    append("dispatch",cost_.dispatch); append("analysis",cost_.analysis);
    return "enabled="+std::to_string(enabled())+", jobs="+std::to_string(jobs_.size())+", bindings="+std::to_string(bindings_.size())+
        ", sampled="+std::to_string(sample_count_)+", scored="+std::to_string(scored_frames_)+
        ", unknown_buffer_states="+std::to_string(unknown_states_)+
        ", pending_lists="+std::to_string(current_?current_->pending.size():0)+"; "+status()+costs.str();
}
namespace
{
void transition(ID3D12GraphicsCommandList *list, ID3D12Resource *resource,
    D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after,
    const d3d12_jitter_command_api &api)
{
    if(before==after) return;
    D3D12_RESOURCE_BARRIER b={}; b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
    api.compute.resource_barrier(list,1,&b);
}
}
bool d3d12_jitter_source::make_buffer(UINT bytes, D3D12_HEAP_TYPE heap_type,
    bool uav, Ptr<ID3D12Resource> &target)
{
    scoped_cpu_cost timing(busy()?&cost_.allocation:nullptr);
    if(busy()) { ++cost_.buffers; cost_.buffer_bytes+=bytes; }
    D3D12_HEAP_PROPERTIES heap={}; heap.Type=heap_type;
    heap.CreationNodeMask=heap.VisibleNodeMask=1;
    D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width=bytes; desc.Height=desc.SampleDesc.Count=1;
    desc.DepthOrArraySize=desc.MipLevels=1;
    desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if(uav) desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    const auto state=heap_type==D3D12_HEAP_TYPE_UPLOAD?D3D12_RESOURCE_STATE_GENERIC_READ:
        (heap_type==D3D12_HEAP_TYPE_READBACK?D3D12_RESOURCE_STATE_COPY_DEST:D3D12_RESOURCE_STATE_COMMON);
    auto hr=device_->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,state,
        nullptr,IID_PPV_ARGS(&target));
    if(FAILED(hr)) { fail("DX12 buffer creation",hr); return false; }
    return true;
}
bool d3d12_jitter_source::upload(std::span<const std::byte> values, Ptr<ID3D12Resource> &target)
{
    if(!make_buffer(static_cast<UINT>(values.size()),D3D12_HEAP_TYPE_UPLOAD,false,target)) return false;
    void *data=nullptr; D3D12_RANGE empty={};
    const auto hr=target->Map(0,&empty,&data);
    if(FAILED(hr)) { fail("DX12 constant upload map",hr); return false; }
    std::memcpy(data,values.data(),values.size());
    D3D12_RANGE written={0,values.size()}; target->Unmap(0,&written); return true;
}
bool d3d12_jitter_source::initialize(ID3D12Device *device)
{
    if(device_ && root_) return true;
    scoped_cpu_cost timing(busy()?&cost_.initialization:nullptr);
    device_=device;
    D3D12_DESCRIPTOR_RANGE ranges[2]={};
    ranges[0]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,5,0,0,0};
    ranges[1]={D3D12_DESCRIPTOR_RANGE_TYPE_UAV,2,0,0,0};
    D3D12_ROOT_PARAMETER parameters[3]={};
    for(UINT i=0;i<2;++i)
    { parameters[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
      parameters[i].DescriptorTable={1,&ranges[i]}; }
    parameters[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[2].Constants={0,0,8};
    D3D12_STATIC_SAMPLER_DESC sampler={};
    sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxLOD=D3D12_FLOAT32_MAX; sampler.MaxAnisotropy=1;
    sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
    D3D12_ROOT_SIGNATURE_DESC desc={3,parameters,1,&sampler,D3D12_ROOT_SIGNATURE_FLAG_NONE};
    Ptr<ID3DBlob> code,errors;
    auto hr=D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&code,&errors);
    if(SUCCEEDED(hr)) hr=device_->CreateRootSignature(0,code->GetBufferPointer(),
        code->GetBufferSize(),IID_PPV_ARGS(&root_));
    for(const auto &entry : {std::pair{"score_constants",std::addressof(score_pipeline_)},
                            std::pair{"extract_constant",std::addressof(extract_pipeline_)}})
    {
        if(FAILED(hr)) break;
        hr=D3DCompile(jitter_constant_shader,std::strlen(jitter_constant_shader),"Twinmeleon constant jitter",
            nullptr,nullptr,entry.first,"cs_5_0",D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,
            0,&code,&errors);
        if(SUCCEEDED(hr))
        { D3D12_COMPUTE_PIPELINE_STATE_DESC p={}; p.pRootSignature=root_.Get();
          p.CS={code->GetBufferPointer(),code->GetBufferSize()};
          hr=device_->CreateComputePipelineState(&p,IID_PPV_ARGS(entry.second->GetAddressOf())); }
    }
    if(FAILED(hr))
    { if(errors) OutputDebugStringA(static_cast<const char *>(errors->GetBufferPointer()));
      root_.Reset(); fail("DX12 shared jitter shader/root",hr); return false; }
    increment_=device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    std::vector<UINT> missing(snapshot_bytes/4,0x7fc00000);
    return upload(std::as_bytes(std::span(missing)),missing_);
}
bool d3d12_jitter_source::prepare(ID3D12Device *device)
{
    if(device_ && root_) return true;
    if(!preparation_.valid())
    {
        Ptr<ID3D12Device> owned(device);
        preparation_=std::async(std::launch::async,[owned]() {
            auto worker=std::make_unique<d3d12_jitter_source>();
            worker->initialize(owned.Get()); return worker;
        });
        status_="Constant jitter: preparing GPU resources in background; zero until ready.";
    }
    if(preparation_.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return false;
    auto prepared=preparation_.get();
    if(!prepared->root_ || !prepared->missing_)
    { status_=prepared->status_; phase_=phase::failed; return false; }
    device_=std::move(prepared->device_); root_=std::move(prepared->root_);
    score_pipeline_=std::move(prepared->score_pipeline_); extract_pipeline_=std::move(prepared->extract_pipeline_);
    missing_=std::move(prepared->missing_); increment_=prepared->increment_;
    status_="Constant jitter: sampling actual constants; zero until ready.";
    return true;
}
void d3d12_jitter_source::set_enabled(bool value)
{
    if(enabled()==value) return;
    jitter_calibration::set_enabled(value);
    ++generation_; current_.reset(); previous_.reset();
    for(auto &j:jobs_) { j->sealed=true; j->cancelled=true; }
}
void d3d12_jitter_source::set_preset(const std::wstring &path)
{
    for(auto &j:jobs_) { j->sealed=true; j->cancelled=true; }
    reset_calibration(path); ++generation_; current_.reset(); previous_.reset();
    candidate_upload_.Reset();
    scheduled_scores_=vector_samples_=0; first_frame_=0;
    // Older command lists still own their resources in jobs_ until completion.
}
bool d3d12_jitter_source::request_calibration()
{
    if(!arm_calibration()) return false;
    cost_={};
    for(auto &j:jobs_) { j->sealed=true; j->cancelled=true; }
    ++generation_; current_.reset(); previous_.reset();
    candidate_upload_.Reset();
    scheduled_scores_=vector_samples_=0; first_frame_=0; return true;
}
void d3d12_jitter_source::use_list(frame_job &j, ID3D12CommandList *list)
{
    if(std::find(j.pending.begin(),j.pending.end(),list)==j.pending.end())
        j.pending.push_back(list);
}
std::shared_ptr<d3d12_jitter_source::frame_job> d3d12_jitter_source::job(
    ID3D12GraphicsCommandList *list, std::uint64_t frame, const d3d12_jitter_command_api &api)
{
    if(!wants_observations() || frame<first_frame_) return {};
    for(auto &j:jobs_)
    {
        if(j->frame<frame && !j->sealed) { j->sealed=true; j->cancelled=true; }
        if(j->generation==generation_ && j->frame==frame && j->binding_list==list)
            return j->frozen?nullptr:j;
    }
    Ptr<ID3D12Device> device;
    auto hr=list->GetDevice(IID_PPV_ARGS(&device));
    if(FAILED(hr)) { fail("DX12 list device",hr); return {}; }
    if(!prepare(device.Get())) return {};
    auto j=std::make_shared<frame_job>(); j->frame=frame; j->generation=generation_;
    j->binding_list=list;
    const UINT size=phase_==phase::ready?16:snapshot_bytes;
    if(busy()) ++cost_.snapshot_jobs;
    if(!make_buffer(size,D3D12_HEAP_TYPE_DEFAULT,false,j->constants)) return {};
    transition(list,j->constants.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST,api);
    api.copy_buffer(list,j->constants.Get(),0,missing_.Get(),0,size);
    transition(list,j->constants.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON,api);
    use_list(*j,list); current_=j; jobs_.push_back(j); return j;
}
bool d3d12_jitter_source::bind_copy(frame_job &j, jitter_constant_binding b, UINT &destination, UINT &size)
{
    destination=0; size=b.bytes;
    if(phase_==phase::ready)
    {
        const auto &c=rule_.candidate;
        if(b.stage!=c.binding.stage || b.slot!=c.binding.slot ||
            b.shader_identity!=c.binding.shader_identity || b.bytes!=c.binding.bytes) return false;
        j.layout={c.binding}; size=8; return true;
    }
    auto found=std::find_if(bindings_.begin(),bindings_.end(),[&](const auto &v) {
        return v.stage==b.stage && v.slot==b.slot && v.bytes==b.bytes && v.shader_identity==b.shader_identity;
    });
    if(found==bindings_.end())
    {
        destination=bindings_.empty()?0:bindings_.back().packed_byte+bindings_.back().bytes;
        if(size>snapshot_bytes-destination) { fail("DX12 constant catalogue capacity",E_OUTOFMEMORY); return false; }
        b.packed_byte=destination; bindings_.push_back(b);
    }
    else destination=found->packed_byte;
    j.layout=bindings_; return true;
}
void d3d12_jitter_source::observe_binding(ID3D12GraphicsCommandList *list, std::uint64_t frame,
    jitter_constant_binding b, ID3D12Resource *buffer, UINT64 offset, const d3d12_jitter_command_api &api, UINT observed_state)
{
    scoped_cpu_cost timing(busy()?&cost_.cb:nullptr);
    if(!wants_observations()) return;
    if(!buffer || b.bytes<8) return;
    if(phase_==phase::ready && (b.stage!=rule_.candidate.binding.stage ||
        b.slot!=rule_.candidate.binding.slot || b.bytes!=rule_.candidate.binding.bytes ||
        b.shader_identity!=rule_.candidate.binding.shader_identity)) return;
    const auto desc=buffer->GetDesc();
    if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_BUFFER || offset>desc.Width || b.bytes>desc.Width-offset)
    { fail("DX12 constant range",E_INVALIDARG); return; }
    D3D12_HEAP_PROPERTIES heap={}; D3D12_HEAP_FLAGS flags={};
    const auto hr=buffer->GetHeapProperties(&heap,&flags);
    if(FAILED(hr)) { fail("DX12 constant heap",hr); return; }
    const bool upload_heap=heap.Type==D3D12_HEAP_TYPE_UPLOAD;
    if(!upload_heap && observed_state==UINT_MAX) { ++unknown_states_; return; }
    auto j=job(list,frame,api); if(!j) return;
    UINT destination=0,size=0; if(!bind_copy(*j,b,destination,size)) return;
    if(phase_==phase::ready) offset+=rule_.candidate.byte_offset;
    const auto before=upload_heap?D3D12_RESOURCE_STATE_GENERIC_READ:static_cast<D3D12_RESOURCE_STATES>(observed_state);
    if(!upload_heap) transition(list,buffer,before,D3D12_RESOURCE_STATE_COPY_SOURCE,api);
    transition(list,j->constants.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST,api);
    api.copy_buffer(list,j->constants.Get(),destination,buffer,offset,size);
    if(busy()) { ++cost_.cb_copies; cost_.cb_bytes+=size; }
    transition(list,j->constants.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON,api);
    if(!upload_heap) transition(list,buffer,D3D12_RESOURCE_STATE_COPY_SOURCE,before,api);
    j->owners.emplace_back(buffer); use_list(*j,list);
}
void d3d12_jitter_source::observe_values(ID3D12GraphicsCommandList *list, std::uint64_t frame,
    jitter_constant_binding b, std::span<const std::byte> values, const d3d12_jitter_command_api &api)
{
    scoped_cpu_cost timing(busy()?&cost_.roots:nullptr);
    if(!wants_observations()) return;
    if(phase_==phase::ready && (b.stage!=rule_.candidate.binding.stage ||
        b.slot!=rule_.candidate.binding.slot || b.bytes!=rule_.candidate.binding.bytes ||
        b.shader_identity!=rule_.candidate.binding.shader_identity)) return;
    auto j=job(list,frame,api); if(!j || values.size()!=b.bytes) return;
    UINT destination=0,size=0; if(!bind_copy(*j,b,destination,size)) return;
    const UINT offset=phase_==phase::ready?rule_.candidate.byte_offset:0;
    // Root constants are CPU immediates, unlike mutable GPU CBs. Updating the
    // last value here and uploading once at the A checkpoint preserves exactly
    // the old last-write-wins snapshot without a resource per root update.
    auto found=std::find_if(j->root_values.begin(),j->root_values.end(),[&](const auto &v) {
        return v.destination==destination;
    });
    if(found==j->root_values.end())
    { j->root_values.push_back({destination,{}}); found=std::prev(j->root_values.end()); }
    found->bytes.assign(values.begin()+offset,values.begin()+offset+size);
}
void d3d12_jitter_source::freeze(ID3D12GraphicsCommandList *list, std::uint64_t frame,
    const d3d12_jitter_command_api &api)
{
    current_.reset();
    if(!wants_observations()) return;
    for(auto &j:jobs_)
        if(j->generation==generation_ && j->frame==frame && j->binding_list==list && !j->cancelled)
        { j->frozen=true; current_=j; input_checkpoint_=true; break; }
    if(current_ && !current_->root_values.empty())
    {
        std::vector<std::byte> packed;
        for(const auto &v:current_->root_values) packed.insert(packed.end(),v.bytes.begin(),v.bytes.end());
        Ptr<ID3D12Resource> uploaded;
        if(!upload(packed,uploaded)) return;
        if(busy()) ++cost_.root_uploads;
        transition(list,current_->constants.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST,api);
        UINT offset=0;
        for(const auto &v:current_->root_values)
        { api.copy_buffer(list,current_->constants.Get(),v.destination,uploaded.Get(),offset,v.bytes.size());
          offset+=static_cast<UINT>(v.bytes.size()); }
        transition(list,current_->constants.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON,api);
        current_->owners.push_back(uploaded);
    }
    if(phase_==phase::sampling && !current_)
        status_="Constant jitter: sampling waits for pre-A constants on the A command list; jobs="+
            std::to_string(jobs_.size())+", catalogue="+std::to_string(bindings_.size())+".";
}
ID3D12Resource *d3d12_jitter_source::evaluate_pair(ID3D12GraphicsCommandList *list,
    std::uint64_t frame, ID3D12Resource *a, temporal_jitter_compensation_mode mode,
    const d3d12_jitter_command_api &api)
{
    poll();
    if(!enabled()) return nullptr;
    if(mode==temporal_jitter_compensation_mode::automatic && !automatic_attempted_ && phase_==phase::idle)
    { request_calibration(); first_frame_=frame+1; return nullptr; }
    if(mode==temporal_jitter_compensation_mode::zero && !busy()) return nullptr;
    auto j=current_;
    if(!j || j->frame!=frame || !j->frozen || j->sealed || j->cancelled || j->layout.empty()) return nullptr;
    j->sealed=true; use_list(*j,list);
    if(phase_==phase::sampling)
    {
        if(std::count_if(jobs_.begin(),jobs_.end(),[&](const auto &v) {
            return v->sample && !v->handled && v->generation==generation_ && !v->cancelled;
        })+sample_count_>=3) return nullptr;
        j->sample=true; j->read_bytes=snapshot_bytes;
        if(!make_buffer(j->read_bytes,D3D12_HEAP_TYPE_READBACK,false,j->readback)) return nullptr;
        transition(list,j->constants.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE,api);
        api.copy_buffer(list,j->readback.Get(),0,j->constants.Get(),0,j->read_bytes);
        transition(list,j->constants.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COMMON,api);
        const auto desc=a->GetDesc(); width_=static_cast<UINT>(desc.Width); height_=desc.Height;
        return nullptr;
    }
    if(!dispatch(*j,list,a,mode,api)) return nullptr;
    return j->vector?j->result.Get():nullptr;
}
bool d3d12_jitter_source::dispatch(frame_job &j, ID3D12GraphicsCommandList *list,
    ID3D12Resource *a, temporal_jitter_compensation_mode mode, const d3d12_jitter_command_api &api)
{
    scoped_cpu_cost timing(busy()?&cost_.dispatch:nullptr);
    const auto desc=a->GetDesc();
    const UINT width=static_cast<UINT>(desc.Width),height=desc.Height;
    if(phase_==phase::scoring && (width!=width_ || height!=height_))
    { fail("DX12 A dimensions changed during calibration",E_INVALIDARG); return false; }
    if(phase_!=phase::scoring && phase_!=phase::ready) return true;
    const bool ready=phase_==phase::ready;
    if(!ready && scheduled_scores_>=calibration_frames) return true;
    if(!ready)
    {
        auto image_desc=desc; image_desc.Flags=D3D12_RESOURCE_FLAG_NONE;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        heap.CreationNodeMask=heap.VisibleNodeMask=1;
        const auto hr=device_->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&image_desc,
            D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&j.image));
        if(FAILED(hr)) { fail("DX12 temporal A snapshot",hr); return false; }
        transition(list,a,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE,api);
        transition(list,j.image.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST,api);
        api.copy_resource(list,j.image.Get(),a);
        transition(list,a,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COMMON,api);
        transition(list,j.image.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON,api);
        j.previous=previous_; previous_=current_;
        if(!j.previous) return true;
    }
    j.vector=ready; j.score=!ready;
    const UINT variants=ready?1:static_cast<UINT>(candidates_.size()*4+1);
    j.read_bytes=ready?16:variants*16;
    if(!make_buffer(j.read_bytes,D3D12_HEAP_TYPE_DEFAULT,true,j.scores) ||
        !make_buffer(16,D3D12_HEAP_TYPE_DEFAULT,true,j.result)) return false;
    D3D12_DESCRIPTOR_HEAP_DESC heap={}; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    heap.NumDescriptors=7; heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    auto hr=device_->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&j.descriptors));
    if(FAILED(hr)) { fail("DX12 jitter descriptors",hr); return false; }
    auto cpu=j.descriptors->GetCPUDescriptorHandleForHeapStart();
    const auto srv=[&](UINT index,ID3D12Resource *resource,bool image,bool candidate) {
        D3D12_SHADER_RESOURCE_VIEW_DESC view={}; view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        if(image) { view.Format=compatible_view_format(resource->GetDesc().Format);
            view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D; view.Texture2D.MipLevels=1; }
        else { view.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;
            view.Format=candidate?DXGI_FORMAT_UNKNOWN:DXGI_FORMAT_R32_TYPELESS;
            view.Buffer.NumElements=static_cast<UINT>(resource->GetDesc().Width)/(candidate?16:4);
            view.Buffer.StructureByteStride=candidate?16:0;
            view.Buffer.Flags=candidate?D3D12_BUFFER_SRV_FLAG_NONE:D3D12_BUFFER_SRV_FLAG_RAW; }
        device_->CreateShaderResourceView(resource,&view,{cpu.ptr+increment_*index});
    };
    if(!ready)
    {
        srv(0,a,true,false); srv(1,j.previous->image.Get(),true,false);
        srv(3,j.previous->constants.Get(),false,false); srv(4,candidate_upload_.Get(),false,true);
        j.owners.push_back(candidate_upload_);
        transition(list,a,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,api);
        transition(list,j.previous->image.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,api);
        transition(list,j.previous->constants.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,api);
        std::vector<std::byte> zeros(j.read_bytes);
        Ptr<ID3D12Resource> zero; if(!upload(zeros,zero)) return false;
        transition(list,j.scores.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST,api);
        api.copy_buffer(list,j.scores.Get(),0,zero.Get(),0,j.read_bytes); j.owners.push_back(zero);
        transition(list,j.scores.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,api);
    }
    srv(2,j.constants.Get(),false,false);
    for(UINT i=0;i<2;++i)
    { D3D12_UNORDERED_ACCESS_VIEW_DESC view={}; view.ViewDimension=D3D12_UAV_DIMENSION_BUFFER;
      view.Buffer.NumElements=i==0?variants:4; view.Buffer.StructureByteStride=i==0?16:4;
      device_->CreateUnorderedAccessView(i==0?j.scores.Get():j.result.Get(),nullptr,&view,{cpu.ptr+increment_*(5+i)}); }
    transition(list,j.constants.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,api);
    transition(list,j.result.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,api);
    ID3D12DescriptorHeap *heaps[]={j.descriptors.Get()};
    api.compute.set_descriptor_heaps(list,1,heaps); api.compute.set_compute_root_signature(list,root_.Get());
    auto gpu=j.descriptors->GetGPUDescriptorHandleForHeapStart();
    api.compute.set_compute_root_descriptor_table(list,0,gpu); gpu.ptr+=increment_*5ULL;
    api.compute.set_compute_root_descriptor_table(list,1,gpu);
    const auto scale=jitter_decode_scale(rule_.candidate.encoding,width,height);
    const bool automatic=mode==temporal_jitter_compensation_mode::automatic;
    for(UINT base=0;base<variants;base+=65535)
    {
        const std::array<UINT,8> settings={width,height,ready?0:variants,ready?0:base,
            std::bit_cast<UINT>(scale[0]),std::bit_cast<UINT>(scale[1]),
            ready&&automatic&&rule_.flip_x?1U:0U,ready&&automatic&&rule_.flip_y?1U:0U};
        api.compute.set_compute_root_constants(list,2,8,settings.data(),0);
        api.compute.set_pipeline_state(list,ready?extract_pipeline_.Get():score_pipeline_.Get());
        api.compute.dispatch(list,1,1,ready?1:std::min(variants-base,65535U));
    }
    auto output=ready?j.result.Get():j.scores.Get();
    D3D12_RESOURCE_BARRIER uav={}; uav.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV; uav.UAV.pResource=output;
    api.compute.resource_barrier(list,1,&uav);
    if(!ready || vector_samples_<8)
    {
        if(!make_buffer(j.read_bytes,D3D12_HEAP_TYPE_READBACK,false,j.readback)) return false;
        transition(list,output,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE,api);
        api.copy_buffer(list,j.readback.Get(),0,output,0,j.read_bytes);
        transition(list,output,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,api);
    }
    transition(list,j.constants.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COMMON,api);
    if(!ready)
    {
        transition(list,a,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COMMON,api);
        transition(list,j.previous->image.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COMMON,api);
        transition(list,j.previous->constants.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COMMON,api);
        ++scheduled_scores_;
    }
    return true;
}
void d3d12_jitter_source::finish_submission(ID3D12CommandQueue *queue, UINT count,
    ID3D12CommandList *const *lists, d3d12_boundary_compositor::queue_signal_fn signal)
{
    std::vector<std::shared_ptr<frame_job>> touched;
    for(auto &j:jobs_) for(UINT i=0;i<count;++i)
    {
        auto found=std::find(j->pending.begin(),j->pending.end(),lists[i]);
        if(found!=j->pending.end())
        { j->pending.erase(found); if(std::find(touched.begin(),touched.end(),j)==touched.end()) touched.push_back(j); }
    }
    if(touched.empty()) return;
    auto it=std::find_if(queues_.begin(),queues_.end(),[&](const auto &q) { return q.queue.Get()==queue; });
    if(it==queues_.end())
    { completion q; q.queue=queue;
      const auto hr=device_->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&q.fence));
      if(FAILED(hr)) { fail("DX12 metadata fence",hr); return; }
      queues_.push_back(q); it=std::prev(queues_.end()); }
    const auto hr=signal(queue,it->fence.Get(),++it->value);
    if(FAILED(hr)) { fail("DX12 metadata queue signal",hr); return; }
    for(auto &j:touched)
    { auto point=std::find_if(j->completions.begin(),j->completions.end(),[&](const auto &q) { return q.queue.Get()==queue; });
      if(point==j->completions.end()) j->completions.push_back(*it); else *point=*it; }
}
void d3d12_jitter_source::discard_recording(ID3D12GraphicsCommandList *list)
{
    for(auto &j:jobs_)
    {
        auto found=std::find(j->pending.begin(),j->pending.end(),list);
        if(found!=j->pending.end()) { j->pending.erase(found); j->cancelled=j->sealed=true; }
    }
}
void d3d12_jitter_source::poll()
{
    scoped_cpu_cost timing(busy()?&cost_.poll:nullptr);
    poll_calibration();
    // Read constants/scalars only after actual GPU completion. Never wait here.
    for(auto &j:jobs_)
    {
        if(j->handled || !j->sealed || !j->pending.empty()) continue;
        bool complete=true;
        for(const auto &point:j->completions)
        { const auto done=point.fence->GetCompletedValue();
          if(done==UINT64_MAX) { fail("DX12 metadata device removed",DXGI_ERROR_DEVICE_REMOVED); return; }
          complete=complete && done>=point.value; }
        if(!complete) continue;
        j->handled=true;
        j->previous.reset(); // This job's GPU has finished reading its predecessor.
        if(j->generation!=generation_ || j->cancelled || !j->readback) continue;
        void *data=nullptr; D3D12_RANGE range={0,j->read_bytes};
        const auto hr=j->readback->Map(0,&range,&data);
        if(FAILED(hr)) { fail("DX12 completed metadata map",hr); return; }
        if(j->sample && sample_count_<3)
        {
            snapshots_[sample_count_].resize(j->read_bytes);
            std::memcpy(snapshots_[sample_count_].data(),data,j->read_bytes);
            sample_frames_[sample_count_++]=j->frame;
        }
        else if(j->score)
        {
            const auto *scores=static_cast<const jitter_temporal_score *>(data);
            if(aggregate_.empty()) aggregate_.resize(j->read_bytes/16);
            for(std::size_t i=0;i<aggregate_.size();++i)
            { aggregate_[i].error+=scores[i].error; aggregate_[i].frames+=scores[i].frames; }
            ++scored_frames_;
        }
        else if(j->vector && vector_samples_<8)
        { const auto *v=static_cast<const UINT *>(data); char text[240];
          sprintf_s(text,"Constant jitter LIVE Automatic: input_pixel=(%.9g,%.9g), valid=%u, sample=%u/8; actual online GPU vector.",
              std::bit_cast<float>(v[0]),std::bit_cast<float>(v[1]),v[2],++vector_samples_);
          status_=text; OutputDebugStringA(text); }
        D3D12_RANGE empty={}; j->readback->Unmap(0,&empty);
    }
    if(phase_==phase::sampling && sample_count_==3)
    {
        scoped_cpu_cost analysis(&cost_.analysis);
        queue_discovery(width_,height_);
    }
    if(phase_==phase::scoring && !candidate_upload_)
    {
        if(!candidates_.empty())
        {
            struct gpu_candidate { UINT offset; float x,y; UINT reserved; };
            std::vector<gpu_candidate> gpu;
            for(const auto &c:candidates_) gpu.push_back({c.binding.packed_byte+c.byte_offset,c.scale_x,c.scale_y,0});
            if(!upload(std::as_bytes(std::span(gpu)),candidate_upload_)) return;
            previous_.reset(); aggregate_.clear();
            status_="Constant jitter: "+std::to_string(candidates_.size())+" variables x 4 signs; scoring 24 temporal pairs.";
        }
    }
    if(phase_==phase::scoring && scored_frames_==calibration_frames)
    { scoped_cpu_cost analysis(&cost_.analysis);
      queue_finish(aggregate_);
      for(auto &j:jobs_) if(!j->sealed) { j->sealed=true; j->cancelled=true; }
      previous_.reset(); current_.reset(); }
    std::erase_if(jobs_,[&](const auto &j) {
        return j->handled && j!=current_ && j!=previous_;
    });
}
}
