#include "host_runtime_surface.hpp"
void RuntimeSurfaceTest() {
    Gpu gpu;
    struct Window {
        HWND value=CreateWindowExW(0,L"STATIC",L"Twmn runtime surface test",WS_POPUP,0,0,640,360,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        ~Window(){if(value)DestroyWindow(value);}
    } window;
    if(!window.value)throw std::runtime_error("Runtime surface test window failed");
    ComPtr<IDXGIFactory4> factory;Check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)),"Runtime surface test factory");
    D3D12_RESOURCE_DESC input{};input.Width=1920;input.Height=1080;input.Format=DXGI_FORMAT_R11G11B10_FLOAT;
    D3D12_RESOURCE_DESC presentation{};presentation.Width=640;presentation.Height=360;presentation.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    const auto original=RuntimeSwapchainDescription(input,{},true);
    ComPtr<IDXGISwapChain1> chain;
    if(factory->CreateSwapChainForHwnd(gpu.queue.Get(),window.value,&original,nullptr,nullptr,&chain)!=DXGI_ERROR_INVALID_CALL)
        throw std::runtime_error("Intermediate R11G11B10 texture did not reproduce the invalid presentation format");
    const auto selected=RuntimeSwapchainDescription(input,presentation,true);
    Check(factory->CreateSwapChainForHwnd(gpu.queue.Get(),window.value,&selected,nullptr,nullptr,&chain),"Native presentation surface swapchain");
    DXGI_SWAP_CHAIN_DESC1 actual{};Check(chain->GetDesc1(&actual),"Runtime surface test description");
    if(actual.Width!=640 || actual.Height!=360 || actual.Format!=presentation.Format || input.Format!=DXGI_FORMAT_R11G11B10_FLOAT)
        throw std::runtime_error("Runtime surface selection modified NGX input or ignored native presentation");
    const auto menu=RuntimeSwapchainDescription(input,presentation,false);
    if(menu.Format!=DXGI_FORMAT_R8G8B8A8_UNORM)throw std::runtime_error("Menu-only runtime format changed");
    input.Width=2540;input.Height=1392;
    presentation.Width=2560;presentation.Height=1440;
    const auto& ui_surface=RuntimePresentationSurface(input,presentation);
    const auto scene_surface=RuntimeSwapchainDescription(input,presentation,true);
    if(ui_surface.Width!=scene_surface.Width || ui_surface.Height!=scene_surface.Height || ui_surface.Width!=2560 || ui_surface.Height!=1440)
        throw std::runtime_error("Early feature and UI presentation surface diverged");
    if(&RuntimePresentationSurface(input,{})!=&input || input.Width!=2540 || input.Height!=1392)
        throw std::runtime_error("Presentation fallback or source input preservation changed");
    input.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
    if(RuntimeSwapchainDescription(input,{},true).Format!=input.Format)
        throw std::runtime_error("Explicit finite fixture lost its supplied presentation format");
    std::cout<<"{\"runtimeSurface\":true,\"invalidIntermediateReproduced\":true,\"sourceTextureUnchanged\":true}"<<std::endl;
}
