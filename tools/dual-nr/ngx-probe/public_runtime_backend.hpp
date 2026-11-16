#pragma once
#include "host_contract.hpp"
#include "host_runtime_surface.hpp"
#include "../input-probe/host_environment.hpp"
#include "public_runtime_events.hpp"
#include "output_observation.hpp"
#include <reshade_api.hpp>
#include <filesystem>
#include <memory>
#include <map>
#include <cstring>

namespace ngx_host {
// Public runtime alternative when the provider rejects host registration.
class PublicRuntimeBackend : public reshade::api::swapchain {
    using Create=bool(*)(reshade::api::device_api,void*,void*,void*,const char*,reshade::api::effect_runtime**);
    using Destroy=void(*)(reshade::api::effect_runtime*);
    inline static PublicRuntimeBackend* active_=nullptr;
    ComPtr<IDXGIFactory4> factory_;
    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<IDXGISwapChain1> chain_;
    HWND window_=nullptr;
    HMODULE provider_=nullptr;
    reshade::api::effect_runtime* runtime_=nullptr;
    Destroy destroy_=nullptr;
    void(*update_)(reshade::api::effect_runtime*)=nullptr;
    bool native_initialized_=false;
    std::map<std::array<uint8_t,16>,uint64_t> private_data_;
    void EnsureLifecycle(reshade::api::effect_runtime* runtime) {
        if(native_initialized_)return;native_initialized_=true;
        auto* device=runtime->get_device();auto* queue=runtime->get_command_queue();
        if(ngx_public_events::seen_device!=device)ngx_public_events::Dispatch<void(*)(reshade::api::device*)>(reshade::addon_event::init_device,device);
        if(ngx_public_events::seen_queue!=queue)ngx_public_events::Dispatch<void(*)(reshade::api::command_queue*)>(reshade::addon_event::init_command_queue,queue);
    }
    void RetireLifecycle(reshade::api::effect_runtime* runtime) {
        if(!native_initialized_)return;native_initialized_=false;
        ngx_public_events::Dispatch<void(*)(reshade::api::command_queue*)>(reshade::addon_event::destroy_command_queue,runtime->get_command_queue());
        ngx_public_events::Dispatch<void(*)(reshade::api::device*)>(reshade::addon_event::destroy_device,runtime->get_device());
        ngx_public_events::seen_device=nullptr;ngx_public_events::seen_queue=nullptr;
    }
public:
    uint64_t get_native() const override{return reinterpret_cast<uint64_t>(chain_.Get());}
    void get_private_data(const uint8_t guid[16],uint64_t* value) const override {
        std::array<uint8_t,16> key;std::memcpy(key.data(),guid,16);const auto found=private_data_.find(key);*value=found==private_data_.end()?0:found->second;
    }
    void set_private_data(const uint8_t guid[16],uint64_t value) override {
        std::array<uint8_t,16> key;std::memcpy(key.data(),guid,16);if(value)private_data_[key]=value;else private_data_.erase(key);
    }
    reshade::api::device* get_device() override{return runtime_->get_device();}
    void* get_hwnd() const override{return window_;}
    reshade::api::resource get_back_buffer(uint32_t index) override{return runtime_->get_back_buffer(index);}
    uint32_t get_back_buffer_count() const override{return runtime_->get_back_buffer_count();}
    uint32_t get_current_back_buffer_index() const override{return runtime_->get_current_back_buffer_index();}
    bool check_color_space_support(reshade::api::color_space space) const override {
        DXGI_COLOR_SPACE_TYPE native;
        switch(space){case reshade::api::color_space::srgb:native=DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;break;case reshade::api::color_space::scrgb:native=DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709;break;case reshade::api::color_space::hdr10_pq:native=DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;break;case reshade::api::color_space::hdr10_hlg:native=DXGI_COLOR_SPACE_YCBCR_FULL_GHLG_TOPLEFT_P2020;break;default:return false;}
        ComPtr<IDXGISwapChain3> chain;Check(chain_.As(&chain),"Public runtime swapchain interface");UINT support=0;
        return SUCCEEDED(chain->CheckColorSpaceSupport(native,&support)) && (support&DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT)!=0;
    }
    reshade::api::color_space get_color_space() const override {
        DXGI_SWAP_CHAIN_DESC1 desc{};Check(chain_->GetDesc1(&desc),"Public runtime color space description");
        // shortcut: this owned surface uses its initial color space; track native SetColorSpace1 before extending HDR mutation support.
        return desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT?reshade::api::color_space::scrgb:reshade::api::color_space::srgb;
    }
    ~PublicRuntimeBackend() {Close();chain_.Reset();if(window_)DestroyWindow(window_);}
    void Close() {
        if(!runtime_)return;
        runtime_->get_command_queue()->wait_idle();
        if(!ngx_public_events::HasDestroy())RetireLifecycle(runtime_);
        destroy_(runtime_);runtime_=nullptr;
        ngx_public_events::initialized=nullptr;ngx_public_events::destroyed=nullptr;
        if(active_==this)active_=nullptr;
    }
    ID3D12Device* Device() const{return device_.Get();}
    ID3D12CommandQueue* Queue() const{return queue_.Get();}
    IDXGIFactory4* Factory() const{return factory_.Get();}
    IDXGISwapChain1* Chain() const{return chain_.Get();}
    HWND Window() const{return window_;}
    reshade::api::effect_runtime* Runtime() const{return runtime_;}
    void Resize(unsigned buffers,unsigned width,unsigned height,DXGI_FORMAT format,unsigned flags) {
        const auto provider=provider_;Close();
        Check(chain_->ResizeBuffers(buffers,width,height,format,flags),"Public effect runtime surface resize");Run(provider);
    }
    void PresentCallbacks() {
        using Call=void(*)(reshade::api::command_queue*,reshade::api::swapchain*,const reshade::api::rect*,const reshade::api::rect*,uint32_t,const reshade::api::rect*);
        ngx_public_events::Dispatch<Call>(reshade::addon_event::present,runtime_->get_command_queue(),static_cast<reshade::api::swapchain*>(this),nullptr,nullptr,0u,nullptr);
    }
    void Update() {update_(runtime_);}
    static bool Available(HMODULE provider) {
        return GetProcAddress(provider,"ReShadeCreateEffectRuntime") && GetProcAddress(provider,"ReShadeDestroyEffectRuntime") && GetProcAddress(provider,"ReShadeUpdateAndPresentEffectRuntime");
    }
    void Retain(IDXGIFactory4* factory,ID3D12Device* device){factory_=factory;device_=device;}
    void Prepare(const Shared& input) {
        D3D12_COMMAND_QUEUE_DESC queue{};
        Check(device_->CreateCommandQueue(&queue,IID_PPV_ARGS(&queue_)),"Public runtime probe queue");
        ngx_output::InstallNativeDevice(device_.Get());ngx_output::InstallNativeQueue(queue_.Get());
        ComPtr<ID3D12CommandAllocator> observer_allocator;ComPtr<ID3D12GraphicsCommandList> observer_list;
        Check(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&observer_allocator)),"Public runtime observer allocator");
        Check(device_->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,observer_allocator.Get(),nullptr,IID_PPV_ARGS(&observer_list)),"Public runtime observer list");
        ngx_output::InstallNativeList(observer_list.Get());Check(observer_list->Close(),"Public runtime observer list close");
        const auto desc=RuntimeSwapchainDescription(input.output,input.presentation,true);
        window_=CreateWindowExW(0,L"STATIC",L"Twinmeleon private runtime",WS_POPUP,0,0,desc.Width,desc.Height,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(!window_)throw std::runtime_error("Public runtime probe window failed");
        Check(factory_->CreateSwapChainForHwnd(queue_.Get(),window_,&desc,nullptr,nullptr,&chain_),"Public runtime probe swapchain");
    }
    void Bootstrap(HMODULE provider) {
        using Factory=HRESULT(WINAPI*)(REFIID,void**);
        ComPtr<IDXGIFactory4> bootstrap;
        Check(Function<Factory>(provider,"CreateDXGIFactory1")(IID_PPV_ARGS(&bootstrap)),"Public runtime native bootstrap");
    }
    void Run(HMODULE provider) {
        provider_=provider;active_=this;
        ngx_public_events::initialized=[](auto* runtime){if(active_)active_->EnsureLifecycle(runtime);};
        ngx_public_events::destroyed=[](auto* runtime){if(active_)active_->RetireLifecycle(runtime);};
        const auto create=Function<Create>(provider,"ReShadeCreateEffectRuntime");
        destroy_=Function<Destroy>(provider,"ReShadeDestroyEffectRuntime");
        update_=Function<void(*)(reshade::api::effect_runtime*)>(provider,"ReShadeUpdateAndPresentEffectRuntime");
        const auto config=input_probe::Utf8((std::filesystem::current_path()/L"ReShade.ini").native());
        reshade::api::effect_runtime* result=nullptr;
        const bool accepted=create(reshade::api::device_api::d3d12,device_.Get(),queue_.Get(),chain_.Get(),config.c_str(),&result);
        twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)<<"{\"event\":\"host_public_runtime_created\",\"created\":"<<(accepted?"true":"false")
            <<",\"runtime_returned\":"<<(result?"true":"false")<<",\"host_addon_registered\":false,\"frame_processing_started\":false}"<<std::endl;
        if(!accepted || !result)throw std::runtime_error("Public effect runtime creation rejected the supplied native objects");
        runtime_=result;EnsureLifecycle(runtime_);
        const auto api=runtime_->get_device()->get_api();
        const auto native=runtime_->get_device()->get_native();
        twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)<<"{\"event\":\"host_public_runtime_objects\",\"api\":"<<static_cast<unsigned>(api)
            <<",\"native_device_matches\":"<<(native==reinterpret_cast<uint64_t>(device_.Get())?"true":"false")
            <<",\"queue_available\":"<<(runtime_->get_command_queue()?"true":"false")
            <<",\"backbuffer_available\":"<<(runtime_->get_current_back_buffer().handle?"true":"false")<<"}"<<std::endl;
        input_probe::ReportHostEnvironment("public_runtime_created_without_host_registration");
    }
};
}
