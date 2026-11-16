#define NOMINMAX
#include "../src/discovery/jitter_constant_locator.hpp"
#include "../src/compositor/d3d11_jitter_source.hpp"
#include <algorithm>
#include <bit>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <thread>
#include <chrono>

namespace
{
using namespace twinmeleon;
using Microsoft::WRL::ComPtr;
void require(bool valid, const char *message)
{
    if(!valid) { std::cerr<<message<<'\n'; std::exit(EXIT_FAILURE); }
}
void hr(HRESULT result, const char *message) { require(SUCCEEDED(result),message); }
std::vector<std::byte> bytes(const std::array<float,4> &values)
{
    std::vector<std::byte> result(sizeof(values));
    std::memcpy(result.data(),values.data(),sizeof(values)); return result;
}
}
void run_jitter_constant_locator_tests()
{
    struct controller : jitter_calibration
    {
        controller() : jitter_calibration("d3d11",{}) {}
        void discover()
        {
            require(arm_calibration(),"Enabled calibration did not arm.");
            bindings_={{2,5,0,16,0}};
            snapshots_={bytes({-.25F,.125F,10,20}),bytes({.375F,-.25F,10,20}),bytes({-.125F,.375F,10,20})};
            queue_discovery(1920,1080);
        }
        void finish()
        {
            require(phase_==phase::scoring,"Background discovery did not return candidates.");
            std::vector<jitter_temporal_score> scores(candidates_.size()*4+1,{10,24});
            scores[2]={5,24}; queue_finish(scores);
        }
        void poll() { poll_calibration(); }
        bool scoring() const { return phase_==phase::scoring; }
    } asynchronous;
    require(!asynchronous.enabled() && !asynchronous.busy() && !asynchronous.rule(),"Jitter is not opt-in by default.");
    asynchronous.set_enabled(true); asynchronous.discover();
    require(asynchronous.busy() && !asynchronous.rule(),"An unfinished calibration exposed a correction rule.");
    for(UINT i=0;i<1000 && !asynchronous.scoring();++i) { asynchronous.poll(); std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
    asynchronous.finish();
    require(asynchronous.busy() && !asynchronous.rule(),"A pending background save exposed a rule.");
    for(UINT i=0;i<1000 && asynchronous.busy();++i) { asynchronous.poll(); std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
    require(asynchronous.rule()!=nullptr,"Background calibration did not publish its result.");
    asynchronous.set_enabled(false);
    require(!asynchronous.rule() && !asynchronous.busy(),"Disabled jitter still applies a saved rule.");
    asynchronous.set_enabled(true); asynchronous.discover(); asynchronous.set_enabled(false);
    for(UINT i=0;i<100;++i) { asynchronous.poll(); std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
    require(!asynchronous.rule() && !asynchronous.busy(),"A cancelled background result re-enabled jitter.");
    const std::array<jitter_constant_binding,1> bindings={{{2,5,256,16,0}}};
    const std::array<std::vector<std::byte>,3> snapshots={bytes({-0.25F,0.125F,10,20}),
        bytes({0.375F,-0.25F,10,20}),bytes({-0.125F,0.375F,10,20})};
    auto found=discover_jitter_constants(bindings,snapshots,1920,1080);
    auto rebased=bindings; rebased[0].first_byte=512;
    require(same_jitter_binding_layout(bindings,rebased),"Upload-ring offsets were mistaken for a changed shader variable.");
    require(found.size()==1 && found[0].byte_offset==0 && found[0].binding.first_byte==256 &&
        found[0].encoding==jitter_encoding::input_pixel,"Discovery lost the actual binding/offset or invented a shift.");
    auto same=snapshots; same[1]=same[2]=same[0];
    require(discover_jitter_constants(bindings,same,1920,1080).empty(),"Invariant constants became jitter candidates.");
    auto invalid=snapshots; invalid[1]=bytes({std::numeric_limits<float>::quiet_NaN(),0,10,20});
    require(discover_jitter_constants(bindings,invalid,1920,1080).empty(),"NaN constant entered discovery.");
    std::array<std::vector<std::byte>,3> ndc;
    for(std::size_t i=0;i<3;++i)
    {
        auto v=jitter_read_pair(snapshots[i],0);
        ndc[i]=bytes({v[0]/960,v[1]/540,10,20});
    }
    found=discover_jitter_constants(bindings,ndc,1920,1080);
    require(std::any_of(found.begin(),found.end(),[](const auto &c) {return c.encoding==jitter_encoding::input_ndc;}),
        "NDC float2 candidates were not decoded using the actual input dimensions.");
    std::array<jitter_temporal_score,5> scores={{{10,24},{12,24},{8,24},{2,23},{9,24}}};
    float improvement=0;
    require(best_jitter_variant(scores,improvement)==2 && std::abs(improvement-0.2F)<0.0001F,
        "Temporal selector ignored signs or accepted an incompletely observed candidate.");
    std::cout<<"Game-constant locator/sign scoring tests passed.\n";
}

void run_jitter_constant_gpu_tests()
{
    if(GetEnvironmentVariableW(L"TWINMELEON_TEST_TEMPORAL_GPU",nullptr,0)==0) return;
    ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context;
    hr(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
        &device,nullptr,&context),"Jitter test device failed.");
    D3D11_BUFFER_DESC cb={}; cb.ByteWidth=16; cb.Usage=D3D11_USAGE_DEFAULT; cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    ComPtr<ID3D11Buffer> constants; hr(device->CreateBuffer(&cb,nullptr,&constants),"Game fixture constant buffer failed.");
    ComPtr<ID3D11Buffer> unrelated; hr(device->CreateBuffer(&cb,nullptr,&unrelated),"Unrelated constant fixture failed.");
    ID3D11Buffer *bound=constants.Get(); context->CSSetConstantBuffers(5,1,&bound);
    constexpr UINT width=128,height=72;
    D3D11_TEXTURE2D_DESC desc={}; desc.Width=width; desc.Height=height;
    desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1; desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
    desc.Usage=D3D11_USAGE_DEFAULT; desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> texture; ComPtr<ID3D11ShaderResourceView> view;
    hr(device->CreateTexture2D(&desc,nullptr,&texture),"Fixture A failed.");
    hr(device->CreateShaderResourceView(texture.Get(),nullptr,&view),"Fixture A SRV failed.");
    constexpr std::array<std::array<float,2>,8> sequence={{{-.375F,.125F},{.25F,-.375F},{-.125F,.25F},{.375F,-.125F},
        {-.25F,.375F},{.125F,-.25F},{-.5F,0},{0,-.5F}}};
    for(const bool pre_a : {false,true}) for(const bool jitter : {true,false})
    {
        wchar_t temp_directory[MAX_PATH]={},temp_file[MAX_PATH]={};
        require(GetTempPathW(MAX_PATH,temp_directory)!=0 && GetTempFileNameW(temp_directory,L"twm",0,temp_file)!=0,
            "Persistence fixture path failed.");
        d3d11_jitter_source source;
        require(!source.request_calibration(),"Disabled DX11 source armed a calibration.");
        source.set_enabled(true);
        source.set_preset(temp_file);
        require(source.request_calibration(),"Calibration did not arm.");
        std::vector<std::array<float,4>> pixels(width*height);
        UINT frame=1;
        for(;frame<300 && source.busy();++frame)
        {
            const auto shift=sequence[frame%sequence.size()];
            // The runtime receives only this genuinely bound buffer. No
            // fixture vector is passed to the locator or compensation API.
            const std::array<float,4> values={shift[0],-shift[1],10,20};
            context->UpdateSubresource(constants.Get(),0,nullptr,values.data(),0,0);
            bound=constants.Get(); context->CSSetConstantBuffers(5,1,&bound);
            ID3D11Buffer *changing=(frame%2)==0?unrelated.Get():nullptr;
            context->PSSetConstantBuffers(3,1,&changing);
            for(UINT y=0;y<height;++y) for(UINT x=0;x<width;++x)
            {
                const float px=static_cast<float>(x)+(jitter?shift[0]:0);
                const float py=static_cast<float>(y)+(jitter?shift[1]:0);
                const float v=.5F+.2F*std::sin(px*.17F)+.15F*std::sin(py*.27F)+.1F*std::sin(px*.23F+py*.31F);
                pixels[y*width+x]={v,v,v,1};
            }
            context->UpdateSubresource(texture.Get(),0,nullptr,pixels.data(),width*16,0);
            if(pre_a)
            {
                source.observe_constant_binding(context.Get(),frame,2,5,constants.Get(),0,16);
                source.snapshot_at_input(frame);
                context->ClearState(); // Like an opaque SDK clearing bindings before the A event.
            }
            source.snapshot_at_a(context.Get(),frame);
            source.evaluate_pair(context.Get(),view.Get(),width,height,temporal_jitter_compensation_mode::automatic);
            if(source.busy()) require(source.result()==nullptr,"DX11 pending calibration applied a vector.");
            context->Flush(); // No swap chain in the test; production Present supplies submission.
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        std::cout<<source.status()<<'\n';
        require(!source.busy(),"GPU scalar query did not complete within the test's frame budget.");
        d3d11_jitter_source reloaded; reloaded.set_preset(temp_file);
        require(reloaded.rule()==nullptr,"Loading a sidecar implicitly enabled DX11 jitter.");
        reloaded.set_enabled(true);
        require((reloaded.rule()!=nullptr)==jitter,"Saved real-variable locator did not survive reload.");
        if(jitter)
        {
            const auto *rule=source.rule();
            require(rule && rule->candidate.binding.stage==2 && rule->candidate.binding.slot==5 &&
                rule->candidate.byte_offset==0 && rule->flip_x && !rule->flip_y,
                "GPU temporal search did not discover the real constant with independent X/Y signs.");
            if(pre_a)
            {
                source.observe_constant_binding(context.Get(),frame,2,5,constants.Get(),0,16);
                source.snapshot_at_input(frame);
            }
            source.snapshot_at_a(context.Get(),frame);
            source.evaluate_pair(context.Get(),view.Get(),width,height,temporal_jitter_compensation_mode::automatic);
            require(source.result()!=nullptr,"Selected binding did not provide an online GPU vector.");
            // The online extractor reads the selected game's binding, including
            // its learned independent signs. No image-based estimator runs here.
            D3D11_BUFFER_DESC read_desc={}; read_desc.ByteWidth=16;
            read_desc.Usage=D3D11_USAGE_STAGING; read_desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            ComPtr<ID3D11Buffer> metadata;
            hr(device->CreateBuffer(&read_desc,nullptr,&metadata),"Vector metadata staging failed.");
            context->CopyResource(metadata.Get(),source.result());
            D3D11_MAPPED_SUBRESOURCE mapped={};
            hr(context->Map(metadata.Get(),0,D3D11_MAP_READ,0,&mapped),"Vector metadata map failed.");
            const auto *vector=static_cast<const UINT *>(mapped.pData);
            const auto last=sequence[(frame-1)%sequence.size()];
            require(std::abs(std::bit_cast<float>(vector[0])+last[0])<0.00001F &&
                std::abs(std::bit_cast<float>(vector[1])+last[1])<0.00001F && vector[2]==1,
                "Online extraction does not match the selected constant and calibrated signs.");
            context->Unmap(metadata.Get(),0);
            // Resource disappears: no stale value may be applied to the next pair.
            bound=nullptr; context->CSSetConstantBuffers(5,1,&bound);
            ++frame;
            if(pre_a) source.snapshot_at_input(frame);
            source.snapshot_at_a(context.Get(),frame);
            source.evaluate_pair(context.Get(),view.Get(),width,height,temporal_jitter_compensation_mode::automatic);
            require(source.result()==nullptr,"Missing constant binding reused an old vector.");
            bound=constants.Get(); context->CSSetConstantBuffers(5,1,&bound);
        }
        else require(source.rule()==nullptr,"A stable input with varying unrelated float2 falsely enabled compensation.");
        const std::wstring sidecar=std::wstring(temp_file)+L".jitter.ini";
        require(DeleteFileW(sidecar.c_str())!=FALSE,"Test locator cleanup failed.");
        const std::wstring report=sidecar+L".scores.txt";
        require(DeleteFileW(report.c_str())!=FALSE,"Test scalar report cleanup failed.");
        require(DeleteFileW(temp_file)!=FALSE,"Test temporary path cleanup failed.");
    }
    std::cout<<"Actual CBV discovery, four-sign temporal GPU scoring and stale-binding tests passed.\n";
}
