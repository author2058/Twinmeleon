#pragma once
#include "host_d3d11.hpp"
#include "host_resource_callbacks.hpp"
#include "driver_shutdown_result.hpp"

namespace ngx_host {
// Public signatures differ only at the graphics-object boundary. Parameter
// ownership, snapshots and feature lifecycle remain in the common host loop.
struct HostNgxApi {
    HostD3D11* d11=nullptr;
    HMODULE module=nullptr;
    ID3D12Device* device=nullptr;
    ID3D12GraphicsCommandList* list=nullptr;
    void PrepareScratch(size_t bytes,ngx_abi::Parameters* parameters,ComPtr<ID3D11Buffer>& scratch11) const {
        if(bytes){if(bytes>UINT_MAX)throw std::runtime_error("D3D11 NGX scratch exceeds buffer size range");D3D11_BUFFER_DESC desc{};desc.ByteWidth=static_cast<UINT>(bytes);desc.BindFlags=D3D11_BIND_UNORDERED_ACCESS;desc.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;Check(d11->device->CreateBuffer(&desc,nullptr,&scratch11),"D3D11 NGX scratch");}
        parameters->Set("Scratch",static_cast<ID3D11Resource*>(scratch11.Get()));
    }
    std::string Name(const char* operation) const {return std::string(d11?"NVSDK_NGX_D3D11_":"NVSDK_NGX_D3D12_")+operation;}
    template<class T> T Get(const char* operation) const {return Function<T>(module,Name(operation).c_str());}
    ngx_abi::Result InitDriver(unsigned long long app,const wchar_t* path,const ngx_abi::Common* common) const {
        if(d11) {
            using Call=ngx_abi::Result(__cdecl*)(unsigned long long,const wchar_t*,ID3D11Device*,ngx_abi::Version,const ngx_abi::Common*);
            return Get<Call>("Init_Ext")(app,path,d11->device.Get(),ngx_abi::version,common);
        }
        return Get<ngx_abi::DriverInit>("Init_Ext")(app,path,device,ngx_abi::version,common);
    }
    ngx_abi::Result InitProject(const char* id,const char* engine,const wchar_t* path) const {
        if(d11) {
            using Call=ngx_abi::Result(__cdecl*)(const char*,unsigned,const char*,const wchar_t*,ID3D11Device*,const ngx_abi::Common*,ngx_abi::Version);
            return Get<Call>("Init_with_ProjectID")(id,0,engine,path,d11->device.Get(),nullptr,ngx_abi::version);
        }
        return Get<ngx_abi::InitProject>("Init_with_ProjectID")(id,0,engine,path,device,nullptr,ngx_abi::version);
    }
    ngx_abi::Result Create(ngx_abi::Feature feature,ngx_abi::Parameters* params,ngx_abi::Handle** handle) const {
        const auto result=d11?Get<ngx_abi::CreateFeature11>("CreateFeature")(d11->context.Get(),feature,params,handle):Get<ngx_abi::CreateFeature>("CreateFeature")(list,feature,params,handle);
        ngx_callbacks::Check();return result;
    }
    ngx_abi::Result Evaluate(const ngx_abi::Handle* handle,ngx_abi::Parameters* params) const {
        const auto result=d11?Get<ngx_abi::EvaluateFeature11>("EvaluateFeature")(d11->context.Get(),handle,params,nullptr):Get<ngx_abi::EvaluateFeature>("EvaluateFeature")(list,handle,params,nullptr);
        ngx_callbacks::Check();return result;
    }
    ngx_abi::Result Shutdown(bool driver,unsigned* result) const {
        if(driver) {
            ngx_driver::shutdown_result::Scope destination(result);
            auto* output=ngx_driver::shutdown_result::Destination();
            if(d11) {using Call=ngx_abi::Result(__cdecl*)(ID3D11Device*,unsigned*);return Get<Call>("Shutdown1")(d11->device.Get(),output);}
            return Get<ngx_abi::DriverShutdown>("Shutdown1")(device,output);
        }
        if(d11) {using Call=ngx_abi::Result(__cdecl*)(ID3D11Device*);return Get<Call>("Shutdown1")(d11->device.Get());}
        return Get<ngx_abi::Shutdown>("Shutdown1")(device);
    }
    void Apply(const ngx_parameters::Block& block,ngx_abi::Parameters* params,std::span<ID3D12Resource* const> resources,ID3D12Resource* scratch=nullptr,ID3D11Resource* scratch11=nullptr) const {
        if(d11) {const auto views=d11->Views(resources);ngx_parameters::Apply(block,params,views,scratch11,&ngx_callbacks::Resolve);}
        else ngx_parameters::Apply(block,params,resources,scratch,&ngx_callbacks::Resolve);
    }
};
}
