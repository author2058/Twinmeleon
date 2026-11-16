#pragma once
#include <d3d12.h>
#include <d3d12shader.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <atomic>
#include <vector>
#include <charconv>
#include <string_view>
#include <string>
#include "dxil_resource_bindings.hpp"

namespace twinmeleon::d3d12_shader_usage {
inline constexpr GUID key{0xc7f0b01c,0x88c6,0x4ca7,{0xa8,0x74,0x3c,0x42,0xa3,0x1f,0xcd,0xb2}};
struct Binding {UINT first=0,count=0,space=0;D3D12_SHADER_VISIBILITY visibility=D3D12_SHADER_VISIBILITY_ALL;UINT kind=3;};
// The PSO owns its immutable reflection metadata. This object never retains
// the PSO, bytecode, device or application resources.
struct Usage final : IUnknown {
    std::atomic<ULONG> references{1};
    HRESULT status=S_OK;
    bool dxil=false;
    std::vector<Binding> bindings;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** output) override {
        if(!output)return E_POINTER;
        *output=nullptr;
        if(iid!=__uuidof(IUnknown))return E_NOINTERFACE;
        *output=static_cast<IUnknown*>(this);AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override{return ++references;}
    ULONG STDMETHODCALLTYPE Release() override{const auto count=--references;if(!count)delete this;return count;}
    bool Uses(UINT shader_register,UINT space,D3D12_SHADER_VISIBILITY visibility,UINT kind=3,bool scalar=false) const {
        for(const auto& binding:bindings)
            if((!scalar || binding.count==1) && binding.kind==kind && binding.space==space && (binding.visibility==D3D12_SHADER_VISIBILITY_ALL || visibility==D3D12_SHADER_VISIBILITY_ALL || binding.visibility==visibility) &&
                shader_register>=binding.first && (binding.count==UINT_MAX || UINT64(shader_register)-binding.first<binding.count))return true;
        return false;
    }
    UINT64 RequiredDescriptors(UINT first,UINT count,UINT space,D3D12_SHADER_VISIBILITY visibility,UINT kind,UINT offset=0) const {
        const UINT64 end=count==UINT_MAX?UINT64(UINT_MAX)+1:UINT64(first)+count;
        UINT64 required=0;
        for(const auto& binding:bindings) {
            if(binding.kind!=kind || binding.space!=space || (visibility!=D3D12_SHADER_VISIBILITY_ALL && binding.visibility!=D3D12_SHADER_VISIBILITY_ALL && visibility!=binding.visibility))continue;
            const auto begin=(std::max)(UINT64(first),UINT64(binding.first));
            const auto last=(std::min)(end,binding.count==UINT_MAX?UINT64(UINT_MAX)+1:UINT64(binding.first)+binding.count);
            if(begin<last)required=(std::max)(required,UINT64(offset)+last-first);
        }
        return required;
    }
};
inline Microsoft::WRL::ComPtr<Usage> Get(ID3D12PipelineState* pipeline);
// Stripping RDEF can leave D3DReflect successful with zero BoundResources.
// The compiler disassembler still exposes the actual SM4/5 declarations.
inline HRESULT Declarations(Usage& usage,const D3D12_SHADER_BYTECODE& code,D3D12_SHADER_VISIBILITY visibility) {
    Microsoft::WRL::ComPtr<ID3DBlob> assembly;
    const auto result=D3DDisassemble(code.pShaderBytecode,code.BytecodeLength,0,nullptr,&assembly);
    if(FAILED(result))return result;
    const std::string_view text(static_cast<const char*>(assembly->GetBufferPointer()),assembly->GetBufferSize());
    bool classic=false;
    for(const auto stage:{"vs_","ps_","cs_","hs_","ds_","gs_"})for(const auto model:{'4','5'}) {
        const auto name=std::string(stage)+model+'_';classic|=text.find(name)!=text.npos;
    }
    if(!classic)return E_NOTIMPL;
    size_t offset=0;
    while(offset<text.size()) {
        const auto end=text.find('\n',offset);auto line=text.substr(offset,end==text.npos?text.size()-offset:end-offset);
        offset=end==text.npos?text.size():end+1;
        const auto start=line.find_first_not_of(" \t\r");if(start==line.npos)continue;line.remove_prefix(start);
        const UINT kind=line.starts_with("dcl_resource_")?2:line.starts_with("dcl_uav_")?3:0;
        if(!kind)continue;
        size_t token=line.npos;
        for(size_t i=1;i+1<line.size();++i)if((line[i-1]==' ' || line[i-1]=='\t') &&
            (line[i]==(kind==2?'t':'u') || line[i]==(kind==2?'T':'U')) && line[i+1]>='0' && line[i+1]<='9'){token=i;break;}
        if(token==line.npos)return E_INVALIDARG;
        UINT first=0,count=1,space=0;
        auto parsed=std::from_chars(line.data()+token+1,line.data()+line.size(),first);
        if(parsed.ec!=std::errc{})return E_INVALIDARG;
        if(parsed.ptr!=line.data()+line.size() && *parsed.ptr=='[') {
            parsed=std::from_chars(parsed.ptr+1,line.data()+line.size(),first);
            if(parsed.ec!=std::errc{} || parsed.ptr==line.data()+line.size() || *parsed.ptr!=':')return E_INVALIDARG;
            UINT last=0;
            if(parsed.ptr+1<line.data()+line.size() && parsed.ptr[1]=='*')count=UINT_MAX;
            else {parsed=std::from_chars(parsed.ptr+1,line.data()+line.size(),last);if(parsed.ec!=std::errc{} || last<first)return E_INVALIDARG;const auto span=UINT64(last)-first+1;count=span>UINT_MAX?UINT_MAX:static_cast<UINT>(span);}
        }
        if(const auto at=line.find("space=");at!=line.npos) {
            const auto value=std::from_chars(line.data()+at+6,line.data()+line.size(),space);
            if(value.ec!=std::errc{})return E_INVALIDARG;
        }
        usage.bindings.push_back({first,count,space,visibility,kind});
    }
    return S_OK;
}
inline void Reflect(Usage& usage,const D3D12_SHADER_BYTECODE& code,D3D12_SHADER_VISIBILITY visibility) {
    if(FAILED(usage.status) || !code.BytecodeLength)return;
    const auto dxil=dxil_resource_bindings::Read({static_cast<const uint8_t*>(code.pShaderBytecode),code.BytecodeLength},
        [&](UINT first,UINT count,UINT space,UINT kind){usage.bindings.push_back({first,count,space,visibility,kind});});
    if(dxil!=dxil_resource_bindings::Result::NotDxil) {
        usage.dxil=true;
        usage.status=dxil==dxil_resource_bindings::Result::Ready?S_OK:
            dxil==dxil_resource_bindings::Result::MissingTable?E_NOTIMPL:HRESULT_FROM_WIN32(ERROR_BAD_FORMAT);
        return;
    }
    Microsoft::WRL::ComPtr<ID3D12ShaderReflection> reflection;
    usage.status=D3DReflect(code.pShaderBytecode,code.BytecodeLength,IID_PPV_ARGS(&reflection));
    if(FAILED(usage.status)){usage.status=Declarations(usage,code,visibility);return;}
    D3D12_SHADER_DESC description{};usage.status=reflection->GetDesc(&description);
    if(FAILED(usage.status))return;
    if(!description.BoundResources){usage.status=Declarations(usage,code,visibility);return;}
    for(UINT i=0;i<description.BoundResources;++i) {
        D3D12_SHADER_INPUT_BIND_DESC binding{};usage.status=reflection->GetResourceBindingDesc(i,&binding);
        if(FAILED(usage.status))return;
        switch(binding.Type) {
        case D3D_SIT_TEXTURE:case D3D_SIT_TBUFFER:case D3D_SIT_STRUCTURED:case D3D_SIT_BYTEADDRESS:
            usage.bindings.push_back({binding.BindPoint,binding.BindCount?binding.BindCount:UINT_MAX,binding.Space,visibility,2});break;
        case D3D_SIT_UAV_RWTYPED:case D3D_SIT_UAV_RWSTRUCTURED:case D3D_SIT_UAV_RWBYTEADDRESS:
        case D3D_SIT_UAV_APPEND_STRUCTURED:case D3D_SIT_UAV_CONSUME_STRUCTURED:case D3D_SIT_UAV_RWSTRUCTURED_WITH_COUNTER:
            usage.bindings.push_back({binding.BindPoint,binding.BindCount?binding.BindCount:UINT_MAX,binding.Space,visibility});break;
        default:break;
        }
    }
}
inline void Created(ID3D12PipelineState* pipeline,const D3D12_GRAPHICS_PIPELINE_STATE_DESC& description) {
    if(Get(pipeline))return;
    Microsoft::WRL::ComPtr<Usage> usage;usage.Attach(new Usage);
    Reflect(*usage.Get(),description.VS,D3D12_SHADER_VISIBILITY_VERTEX);
    Reflect(*usage.Get(),description.PS,D3D12_SHADER_VISIBILITY_PIXEL);
    Reflect(*usage.Get(),description.HS,D3D12_SHADER_VISIBILITY_HULL);
    Reflect(*usage.Get(),description.DS,D3D12_SHADER_VISIBILITY_DOMAIN);
    Reflect(*usage.Get(),description.GS,D3D12_SHADER_VISIBILITY_GEOMETRY);
    pipeline->SetPrivateDataInterface(key,usage.Get());
}
inline void Created(ID3D12PipelineState* pipeline,const D3D12_COMPUTE_PIPELINE_STATE_DESC& description) {
    if(Get(pipeline))return;
    Microsoft::WRL::ComPtr<Usage> usage;usage.Attach(new Usage);
    Reflect(*usage.Get(),description.CS,D3D12_SHADER_VISIBILITY_ALL);
    pipeline->SetPrivateDataInterface(key,usage.Get());
}
inline Microsoft::WRL::ComPtr<Usage> Get(ID3D12PipelineState* pipeline) {
    Microsoft::WRL::ComPtr<Usage> usage;if(!pipeline)return usage;
    IUnknown* object=nullptr;UINT size=sizeof(object);
    if(SUCCEEDED(pipeline->GetPrivateData(key,&size,&object)) && object)usage.Attach(static_cast<Usage*>(object));
    return usage;
}
}
