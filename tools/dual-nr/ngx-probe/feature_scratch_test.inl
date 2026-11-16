#include "host_ngx_api.hpp"
#include "host_feature_lifetimes.hpp"

void FeatureScratchTest() {
    ngx_host::HostD3D11 bridge;
    Check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
        &bridge.device,nullptr,&bridge.context),"feature scratch D3D11 device");
    ngx_host::HostNgxApi api;api.d11=&bridge;
    struct State {ComPtr<ID3D11Buffer> scratch;};
    ngx_parameters::FeatureLifetimes source;auto first=source.Create(1),second=source.Create(2);
    ngx_host::FeatureStates<State> states;states.Sync(source.Snapshot(),[](State& state){state=State{};});
    OwnedParameters params;
    states.Select(1);api.PrepareScratch(256,&params,states.Active().scratch);auto* saved=states.Active().scratch.Get();
    states.Select(2);api.PrepareScratch(512,&params,states.Active().scratch);
    if(states.Active().scratch.Get()==saved)throw std::runtime_error("Two features share one D3D11 scratch buffer");
    D3D11_BUFFER_DESC desc{};states.Active().scratch->GetDesc(&desc);
    if(desc.ByteWidth!=512)throw std::runtime_error("Second feature scratch dimensions changed");
    states.Select(1);states.Active().scratch->GetDesc(&desc);
    if(states.Active().scratch.Get()!=saved || desc.ByteWidth!=256)throw std::runtime_error("First feature scratch was not restored");
    ngx_parameters::Block block;block.values.push_back({{"Scratch",ngx_parameters::Kind::d3d11,0,0},ngx_parameters::scratch_binding});
    const std::span<ID3D12Resource* const> empty;
    api.Apply(block,&params,empty,nullptr,states.Active().scratch.Get());
    if(params.values.at("Scratch").bits!=reinterpret_cast<uintptr_t>(saved))throw std::runtime_error("D3D11 scratch binding used the other feature");
    states.Clear([](State& state){state=State{};});
    std::cout<<"{\"featureScratchD3D11\":true,\"independentBuffers\":true,\"restoredBinding\":true,\"retired\":true}"<<std::endl;
}
