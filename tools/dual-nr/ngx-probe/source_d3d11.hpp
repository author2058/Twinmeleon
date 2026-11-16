#pragma once
#include "host_source.hpp"
#include <d3d11_4.h>

// The shared GPU transport remains D3D12; the host exposes the source API. This adapter owns only
// same-adapter GPU handoff and typed public-parameter resource translation.
namespace ngx_source11 {
using namespace ngx_host;
inline void STDMETHODCALLTYPE Execute(ID3D12CommandQueue* queue,UINT count,ID3D12CommandList*const* lists) { queue->ExecuteCommandLists(count,lists); }
inline ComPtr<ID3D11Resource> Import(ID3D11Device* source,ID3D12Device* device,ID3D12Resource* resource) {
    ComPtr<ID3D11Device1> device1; Check(source->QueryInterface(IID_PPV_ARGS(&device1)),"D3D11 shared resource device");
    HANDLE handle=nullptr; Check(device->CreateSharedHandle(resource,nullptr,GENERIC_ALL,nullptr,&handle),"D3D12 handoff resource handle");
    ComPtr<ID3D11Texture2D> texture; const auto status=device1->OpenSharedResource1(handle,IID_PPV_ARGS(&texture)); CloseHandle(handle); Check(status,"D3D11 open handoff texture"); ComPtr<ID3D11Resource> result; Check(texture.As(&result),"D3D11 imported resource interface"); return result;
}
struct Bridge {
    ComPtr<ID3D11Device> source;
    ComPtr<ID3D11DeviceContext4> context;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12Fence> to12,to11;
    ComPtr<ID3D11Fence> signal11,wait11;
    UINT64 input_value=0,output_value=0;
    ComPtr<ID3DDeviceContextState> copy_state;
    ComPtr<ID3D11ComputeShader> depth_shader;
    ComPtr<ID3D11Buffer> depth_size;
    struct Resource { ComPtr<ID3D11Resource> original,imported; ComPtr<ID3D12Resource> transport; ComPtr<ID3D11ShaderResourceView> depth_view; ComPtr<ID3D11UnorderedAccessView> depth_target; };
    std::map<ID3D11Resource*,Resource> resources;
    explicit Bridge(ID3D11DeviceContext* input,ID3D11Resource* anchor) {
        if(input->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) throw std::runtime_error("DX11 source requires an immediate context; deferred submission is not implemented");
        // ReShade's NGX-facing context may be a proxy while its public runtime
        // exposes the native context. Textures retain their native device owner.
        anchor->GetDevice(&source);
        ComPtr<ID3D11DeviceContext> immediate;source->GetImmediateContext(&immediate);
        Check(immediate.As(&context),"D3D11 shared fence context");
        ComPtr<IDXGIDevice> dxgi; ComPtr<IDXGIAdapter> adapter;
        Check(source.As(&dxgi),"D3D11 source adapter interface"); Check(dxgi->GetAdapter(&adapter),"D3D11 source adapter");
        Check(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)),"Same-adapter D3D12 transport device");
        D3D12_COMMAND_QUEUE_DESC desc{}; Check(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue)),"D3D11 transport queue");
        ComPtr<ID3D11Device5> device5; Check(source.As(&device5),"D3D11 shared fence device");
        for(unsigned i=0;i<2;++i) {
            auto& fence=i?to11:to12; auto& imported=i?wait11:signal11;
            Check(device->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&fence)),"D3D11 handoff fence");
            HANDLE handle=nullptr; Check(device->CreateSharedHandle(fence.Get(),nullptr,GENERIC_ALL,nullptr,&handle),"D3D11 handoff fence handle");
            const auto status=device5->OpenSharedFence(handle,IID_PPV_ARGS(&imported)); CloseHandle(handle); Check(status,"D3D11 handoff fence import");
        }
        continuation::report("source11_bridge",",\"source_api\":\"D3D11\",\"transport_api\":\"D3D12\",\"same_adapter\":true,\"cpu_framebuffer_readback\":false");
    }
    ~Bridge() { for(const auto& [key,value]:resources) continuation::ForgetResource(value.transport.Get()); }
    ID3D12Resource* Bind(ID3D11Resource* original,bool depth=false,DXGI_FORMAT read_format=DXGI_FORMAT_UNKNOWN) {
        if(auto found=resources.find(original);found!=resources.end()) return found->second.transport.Get();
        ComPtr<ID3D11Device> owner;original->GetDevice(&owner);
        ComPtr<IUnknown> expected,actual;Check(source.As(&expected),"D3D11 source device identity");Check(owner.As(&actual),"D3D11 resource device identity");
        if(expected.Get()!=actual.Get())throw std::runtime_error("D3D11 resource belongs to a different source device");
        ComPtr<ID3D11Texture2D> texture; Check(original->QueryInterface(IID_PPV_ARGS(&texture)),"D3D11 transport currently requires a 2D texture");
        D3D11_TEXTURE2D_DESC source_desc{}; texture->GetDesc(&source_desc);
        if(source_desc.MipLevels!=1 || source_desc.ArraySize!=1 || source_desc.SampleDesc.Count!=1 || source_desc.Usage!=D3D11_USAGE_DEFAULT) throw std::runtime_error("DX11 transport requires default-usage single-subresource non-MSAA textures");
        const bool convert=depth && source_desc.Format!=DXGI_FORMAT_R32_FLOAT;
        D3D12_RESOURCE_DESC desc{}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; desc.Width=source_desc.Width; desc.Height=source_desc.Height; desc.DepthOrArraySize=desc.MipLevels=1; desc.Format=convert?DXGI_FORMAT_R32_FLOAT:source_desc.Format; desc.SampleDesc=source_desc.SampleDesc; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS|D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        if(convert || (source_desc.BindFlags&D3D11_BIND_UNORDERED_ACCESS))desc.Flags|=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        continuation::report("source11_resource",",\"width\":"+std::to_string(desc.Width)+",\"height\":"+std::to_string(desc.Height)+",\"format\":"+std::to_string(desc.Format)+",\"source_format\":"+std::to_string(source_desc.Format)+",\"source_bind_flags\":"+std::to_string(source_desc.BindFlags)+",\"flags\":"+std::to_string(desc.Flags));
        Resource value; value.original=original; value.transport=Texture(device.Get(),desc,true,D3D12_RESOURCE_STATE_COMMON); value.imported=Import(source.Get(),device.Get(),value.transport.Get());
        if(convert) {
            if(!copy_state) {
                ComPtr<ID3D11Device1> device1; Check(source.As(&device1),"DX11 isolated copy state device"); const auto feature=source->GetFeatureLevel(); D3D_FEATURE_LEVEL chosen{};
                Check(device1->CreateDeviceContextState(0,&feature,1,D3D11_SDK_VERSION,__uuidof(ID3D11Device),&chosen,&copy_state),"DX11 isolated depth copy state");
                ComPtr<ID3DBlob> code,error; const auto compiled=D3DCompile(depth_copy_shader,strlen(depth_copy_shader),"Twinmeleon depth copy",nullptr,nullptr,"main","cs_5_0",0,0,&code,&error);
                if(FAILED(compiled))throw std::runtime_error(error?std::string(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize()):"DX11 depth shader compilation failed");
                Check(source->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&depth_shader),"DX11 depth copy shader");
                D3D11_BUFFER_DESC buffer{}; buffer.ByteWidth=16; buffer.BindFlags=D3D11_BIND_CONSTANT_BUFFER; Check(source->CreateBuffer(&buffer,nullptr,&depth_size),"DX11 depth copy dimensions");
            }
            D3D11_SHADER_RESOURCE_VIEW_DESC read{}; read.Format=read_format!=DXGI_FORMAT_UNKNOWN?read_format:DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS; read.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D; read.Texture2D.MipLevels=1;
            Check(source->CreateShaderResourceView(original,&read,&value.depth_view),"DX11 source depth view");
            D3D11_UNORDERED_ACCESS_VIEW_DESC write{}; write.Format=DXGI_FORMAT_R32_FLOAT; write.ViewDimension=D3D11_UAV_DIMENSION_TEXTURE2D;
            Check(source->CreateUnorderedAccessView(value.imported.Get(),&write,&value.depth_target),"DX11 shared depth target view");
        }
        continuation::InitialState(value.transport.Get(),D3D12_RESOURCE_STATE_COMMON);
        const auto result=value.transport.Get(); resources.emplace(original,std::move(value)); return result;
    }
    ngx_parameters::Snapshot Translate(ngx_parameters::Snapshot snapshot) {
        for(auto& value:snapshot.values) if(value.kind==ngx_parameters::Kind::d3d11) {
            // Resource addresses are translated, but the public parameter type stays D3D11.
            if(value.bits && value.name!="Scratch")value.bits=reinterpret_cast<uintptr_t>(Bind(reinterpret_cast<ID3D11Resource*>(value.bits)));
        }
        for(auto& value:snapshot.values) if(value.kind==ngx_parameters::Kind::pointer && value.bits) if(auto found=resources.find(reinterpret_cast<ID3D11Resource*>(value.bits));found!=resources.end())value.bits=reinterpret_cast<uintptr_t>(found->second.transport.Get());
        return snapshot;
    }
    void Before12() {
        Check(context->Signal(signal11.Get(),++input_value),"D3D11 input ready signal"); context->Flush();
        Check(queue->Wait(to12.Get(),input_value),"D3D12 wait for D3D11 input");
    }
    void After12() {
        Check(queue->Signal(to11.Get(),++output_value),"D3D12 output ready signal");
        Check(context->Wait(wait11.Get(),output_value),"D3D11 wait for D3D12 output");
    }
    void CopyInput(const Resource& value) {
        if(value.depth_view) {
            ComPtr<ID3DDeviceContextState> previous; context->SwapDeviceContextState(copy_state.Get(),&previous);
            const auto desc=value.transport->GetDesc(); const unsigned size[]={static_cast<unsigned>(desc.Width),desc.Height,static_cast<unsigned>(desc.Width),desc.Height}; context->UpdateSubresource(depth_size.Get(),0,nullptr,size,0,0);
            auto buffer=depth_size.Get(); auto read=value.depth_view.Get(); auto write=value.depth_target.Get();
            context->CSSetShader(depth_shader.Get(),nullptr,0); context->CSSetConstantBuffers(0,1,&buffer); context->CSSetShaderResources(0,1,&read); context->CSSetUnorderedAccessViews(0,1,&write,nullptr); context->Dispatch((size[2]+7)/8,(size[3]+7)/8,1);
            context->SwapDeviceContextState(previous.Get(),nullptr);
        } else context->CopyResource(value.imported.Get(),value.original.Get());
    }
    template<class NativeEvaluate>
    ngx_abi::Result Evaluate(ID3D11DeviceContext* input,unsigned long long evaluation,ngx_abi::Parameters* params,ngx_abi::Feature feature,unsigned long long feature_id,const std::shared_ptr<const ngx_parameters::FeatureLease>& feature_lease,const ngx_parameters::Snapshot& creation,const ngx_parameters::Snapshot& evaluation_state,NativeEvaluate native_evaluate) {
        if(input->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)throw std::runtime_error("DX11 source requires an immediate context; deferred submission is not implemented");
        continuation::Segment segment; segment.evaluation=evaluation;
        unsigned i=0; for(const char* name:{"Color","Depth","MotionVectors","Output"}) { ID3D11Resource* resource=nullptr; NgxCheck(params->Get(name,&resource),"DX11 source required resource"); if(!resource)throw std::runtime_error("DX11 source required resource is null"); segment.inputs[i]=Bind(resource,i==1); ++i; }
        const auto created=Translate(creation),evaluated=Translate(evaluation_state);
        std::array<ID3D12Resource*,4> primary; for(i=0;i<primary.size();++i)primary[i]=segment.inputs[i].Get();
        auto frame=ngx_source::PrepareFrame(feature,feature_id,created,evaluated,primary,{},params);
        frame.feature_lease=feature_lease;
        ngx_pixels::ParameterEvidence(params,frame.frame.evaluation,evaluation,false,ngx_pixels::Selected(evaluation));
        std::vector<ID3D12Resource*> bindings(primary.begin(),primary.end()); for(const auto& resource:frame.resources)bindings.push_back(resource.Get());
        ngx_source::frames[evaluation]=std::move(frame);
        if(!ngx_source::AcceptInput(queue.Get(),segment,ngx_stage,Execute)) {ngx_source::frames.erase(evaluation);return native_evaluate();}
        for(const auto& [key,value]:resources) if(value.transport.Get()!=primary[3]) CopyInput(value);
        Before12();
        if(twmn_diagnostics::Detailed()) continuation::report("source11_input_ready",",\"evaluation\":"+std::to_string(evaluation)+",\"fence\":"+std::to_string(input_value));
        ngx_source::session->CaptureInputs(queue.Get(),segment);
        const auto result=native_evaluate();
        if(!ngx_source::session->pending)return result;
        if(ngx_abi::Failed(result))return result;
        if(ngx_source::replace_evaluation) {
            ID3D11Resource* output=nullptr; NgxCheck(params->Get("Output",&output),"DX11 native output");
            const auto& target=resources.at(output); context->CopyResource(target.imported.Get(),target.original.Get());
            Before12();
            if(twmn_diagnostics::Detailed()) continuation::report("source11_native_ready",",\"evaluation\":"+std::to_string(evaluation)+",\"fence\":"+std::to_string(input_value));
            ngx_source::session->Boundary(queue.Get(),segment);
        }
        After12();
        if(ngx_source::replace_evaluation) {
            ID3D11Resource* output=nullptr; NgxCheck(params->Get("Output",&output),"DX11 return target");
            const auto& target=resources.at(output); context->CopyResource(target.original.Get(),target.imported.Get());
            for(size_t j=primary.size();j<bindings.size();++j) for(const auto& [key,value]:resources) if(value.transport.Get()==bindings[j])context->CopyResource(value.original.Get(),value.imported.Get());
        }
        Check(context->Signal(signal11.Get(),++input_value),"D3D11 writeback completion signal"); context->Flush();
        WaitFence(to12.Get(),input_value,ngx_source::session->gpu_event,ngx_source::deadline);
        std::erase_if(resources,[&](const auto& entry){if(std::find(bindings.begin(),bindings.end(),entry.second.transport.Get())!=bindings.end())return false;continuation::ForgetResource(entry.second.transport.Get());return true;});
        if(twmn_diagnostics::Detailed()) continuation::report("source11_output_complete",",\"evaluation\":"+std::to_string(evaluation)+",\"fence\":"+std::to_string(input_value)+",\"completed\":"+std::to_string(to12->GetCompletedValue()));
        return result;
    }
};
inline std::unique_ptr<Bridge> bridge;
}
