#pragma once
inline void AudienceFgSharingTest() {
    Gpu gpu;ComPtr<IDXGIFactory4> factory;ComPtr<IDXGIAdapter> adapter;
    Check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)),"FG sharing factory");
    Check(factory->EnumAdapterByLuid(gpu.device->GetAdapterLuid(),IID_PPV_ARGS(&adapter)),"FG sharing adapter");
    for(const auto level:{D3D_FEATURE_LEVEL_11_0,D3D_FEATURE_LEVEL_11_1}) {
        ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> context;
        Check(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            &level,1,D3D11_SDK_VERSION,&device,nullptr,&context),"FG sharing D3D11 device");
        ComPtr<ID3D11Device1> modern;Check(device.As(&modern),"FG sharing D3D11.1");
        D3D11_FEATURE_DATA_D3D11_OPTIONS options{};Check(device->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS,&options,sizeof(options)),"FG sharing capabilities");
        for(const bool renderable:{false,true}) {
            D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=32;desc.Height=16;
            desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS|D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
            if(renderable)desc.Flags|=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            auto texture=Texture(gpu.device.Get(),desc,true,D3D12_RESOURCE_STATE_COMMON);
            HANDLE handle=nullptr;Check(gpu.device->CreateSharedHandle(texture.Get(),nullptr,GENERIC_ALL,nullptr,&handle),"FG sharing handle");
            ComPtr<ID3D11Texture2D> opened;const auto result=modern->OpenSharedResource1(handle,IID_PPV_ARGS(&opened));CloseHandle(handle);
            if(renderable)Check(result,"FG publication texture must be shareable with D3D11");
            std::cout<<"{\"audienceSharing\":true,\"featureLevel\":"<<static_cast<unsigned>(level)<<",\"extendedSharing\":"<<options.ExtendedResourceSharing
                <<",\"resourceFlags\":"<<desc.Flags<<",\"openHresult\":"<<static_cast<unsigned>(result)<<"}"<<std::endl;
        }
    }
}
