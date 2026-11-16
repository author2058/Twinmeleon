#define NOMINMAX
#include "../src/discovery/d3d12_downstream_replay.hpp"
#include "../tools/dual-nr/ngx-probe/continuation.hpp"
#include <d3d12sdklayers.h>
#include <array>
#include <iostream>
#include <stdexcept>
using Microsoft::WRL::ComPtr;
namespace replay=twinmeleon::downstream_replay;
void check(HRESULT result,const char* operation) {if(FAILED(result))throw std::runtime_error(std::string(operation)+" HRESULT="+std::to_string(static_cast<unsigned>(result)));}
int main(){try {
    // A disabled, unused replay must not create a catalog at a resize boundary.
    check(replay::retire_swapchain_buffers({}).empty()?S_OK:E_FAIL,"unused retirement");
    ComPtr<ID3D12Debug> debug;check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)),"debug layer");debug->EnableDebugLayer();
    ComPtr<ID3D12Device> device;check(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&device)),"device");
    D3D12_COMMAND_QUEUE_DESC queue_desc{};ComPtr<ID3D12CommandQueue> queue;
    check(device->CreateCommandQueue(&queue_desc,IID_PPV_ARGS(&queue)),"queue");
    ComPtr<IDXGIFactory2> factory;check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)),"factory");
    DXGI_SWAP_CHAIN_DESC1 desc{};desc.Width=desc.Height=64;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count=1;desc.BufferCount=2;desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;desc.AlphaMode=DXGI_ALPHA_MODE_PREMULTIPLIED;
    ComPtr<IDXGISwapChain1> chain;check(factory->CreateSwapChainForComposition(queue.Get(),&desc,nullptr,&chain),"swap chain");
    ComPtr<ID3D12CommandAllocator> allocator;ComPtr<ID3D12GraphicsCommandList> list;
    check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)),"allocator");
    check(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)),"list");
    D3D12_RESOURCE_DESC texture{};texture.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;texture.Width=texture.Height=8;
    texture.DepthOrArraySize=texture.MipLevels=1;texture.Format=desc.Format;texture.SampleDesc.Count=1;
    D3D12_HEAP_PROPERTIES memory{};memory.Type=D3D12_HEAP_TYPE_DEFAULT;
    ComPtr<ID3D12Resource> unrelated;
    check(device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&texture,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&unrelated)),"unrelated texture");
    D3D12_DESCRIPTOR_HEAP_DESC heap_desc{};heap_desc.NumDescriptors=1;ComPtr<ID3D12DescriptorHeap> heap;
    check(device->CreateDescriptorHeap(&heap_desc,IID_PPV_ARGS(&heap)),"descriptor heap");
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};srv.Format=texture.Format;srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;srv.Texture2D.MipLevels=1;
    replay::configure(true);replay::defer_present_finish=true;
    replay::created(unrelated.Get(),D3D12_RESOURCE_STATE_COMMON);
    replay::view(device.Get(),heap->GetCPUDescriptorHandleForHeapStart(),2,unrelated.Get(),nullptr,&srv);
    const auto present=D3D12_RESOURCE_STATE_PRESENT;
    ComPtr<ID3D12Resource> buffer;check(chain->GetBuffer(0,IID_PPV_ARGS(&buffer)),"old buffer");
    const std::array<ID3D12Resource*,1> old{buffer.Get()};
    auto owner=std::make_shared<continuation::State>();owner->source=list;
    owner->tape->operations.reserve(16);
    {
        bool captured_native=false;
        owner->tape->operations.emplace_back([](ID3D12GraphicsCommandList*){});
        const auto* prior=owner->tape.get();
        {
            const replay::native_evaluation_scope native_work;
            ngx_command_tape::Capture(26,list.Get(),*owner->tape,[&]{captured_native=true;});
        }
        if(captured_native || !owner->tape->opaque)throw std::runtime_error("Unobserved NGX work left a partially replayable tape");
        replay::route_callbacks callbacks{};
        callbacks.execution_active=+[]()noexcept{return true;};
        callbacks.begin_commands=+[](ID3D12GraphicsCommandList*)noexcept{};
        callbacks.end_commands=+[](ID3D12GraphicsCommandList*)noexcept{return true;};
        callbacks.submitted=+[](ID3D12CommandQueue*,UINT,ID3D12CommandList*const*)noexcept{};
        const auto* previous=replay::route_observer.exchange(&callbacks);
        continuation::registry.emplace(list.Get(),owner);
        const bool replaced=bool(continuation::CompileDeferred(queue.Get(),list.Get()));
        continuation::registry.erase(list.Get());replay::route_observer=previous;
        if(replaced)throw std::runtime_error("Opaque native NGX work was replaced by an incomplete private list");
        ngx_command_tape::ResetTape(owner->tape);
        if(owner->tape.get()!=prior || owner->tape->opaque || owner->tape->operations.capacity()<16)
            throw std::runtime_error("Native recording retirement lost normal reusable tape storage");
    }
    D3D12_TEXTURE_BARRIER enhanced{};enhanced.pResource=buffer.Get();
    D3D12_BARRIER_GROUP group{};group.Type=D3D12_BARRIER_TYPE_TEXTURE;group.NumBarriers=1;group.pTextureBarriers=&enhanced;
    ngx_command_tape::Capture(80,list.Get(),*owner->tape,[&]{
        auto snapshot=std::make_shared<continuation::ngx_native_only::Barriers>(1,&group);
        owner->tape->operations.emplace_back([snapshot](ID3D12GraphicsCommandList*){});
    });
    if(owner->tape->references.size()!=1 || owner->tape->references[0]!=buffer.Get())
        throw std::runtime_error("Enhanced barrier ownership was absent from the recording's resource identities");
    auto pooled=std::make_shared<continuation::RecordingObjects>();pooled->captured=owner->tape;owner->recordings.push_back(pooled);
    ngx_command_tape::ResetTape(owner->tape);
    owner->tape->references.push_back(unrelated.Get());owner->tape->operations.emplace_back([](ID3D12GraphicsCommandList*){});
    continuation::Segment prefix;prefix.prefix_tape=std::make_shared<ngx_command_tape::Tape>();
    D3D12_RESOURCE_BARRIER classic{};classic.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    classic.Transition={buffer.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,present,present};
    ngx_command_tape::Capture(26,list.Get(),*prefix.prefix_tape,[&]{
        auto snapshot=ngx_command_tape::FreezeBarriers(1,&classic);
        prefix.prefix_tape->operations.emplace_back([snapshot](ID3D12GraphicsCommandList*){});
    });
    owner->segments.push_back(std::move(prefix));
    auto unrelated_tape=std::make_shared<ngx_command_tape::Tape>();
    unrelated_tape->references.push_back(unrelated.Get());unrelated_tape->operations.emplace_back([](ID3D12GraphicsCommandList*){});
    auto unrelated_recording=std::make_shared<continuation::RecordingObjects>();unrelated_recording->captured=unrelated_tape;owner->recordings.push_back(unrelated_recording);
    continuation::registry.emplace(list.Get(),owner);
    replay::seed(list.Get(),buffer.Get(),1,&present);
    const auto common=D3D12_RESOURCE_STATE_COMMON;replay::seed(list.Get(),unrelated.Get(),2,&common);
    buffer.Reset();
    const auto blocked=chain->ResizeBuffers(2,96,96,DXGI_FORMAT_UNKNOWN,0);
    if(blocked!=DXGI_ERROR_INVALID_CALL)throw std::runtime_error("Pending replay seed did not reproduce ResizeBuffers failure");
    if(const auto error=replay::retire_swapchain_buffers(old);!error.empty())throw std::runtime_error(error);
    if(replay::seed_pending(1) || !replay::seed_pending(2))throw std::runtime_error("Retirement did not select only the old buffer's source");
    if(chain->ResizeBuffers(2,96,96,DXGI_FORMAT_UNKNOWN,0)!=DXGI_ERROR_INVALID_CALL)
        throw std::runtime_error("Cached recording lease did not reproduce the remaining resize failure");
    if(const auto error=continuation::RetireBackBuffers(old);!error.empty())throw std::runtime_error(error);
    if(!pooled->captured->opaque || !pooled->captured->operations.empty() || pooled->captured->operations.capacity()<16 || !owner->segments[0].prefix_tape->opaque)
        throw std::runtime_error("Retirement left a cached recording alias alive or lost reusable storage");
    if(unrelated_tape->opaque || unrelated_tape->operations.size()!=1)throw std::runtime_error("Unrelated cached recording was invalidated");
    if(owner->tape->opaque || owner->tape->operations.size()!=1)throw std::runtime_error("Unrelated current recording was invalidated");
    check(chain->ResizeBuffers(2,96,96,DXGI_FORMAT_UNKNOWN,0),"resize after retirement");
    struct Contents {ID3D12Resource* expected;unsigned count=0;} contents{unrelated.Get()};
    std::atomic_bool ready=false;
    if(!replay::handoff_descriptor_contents(+[](void* context,SIZE_T,UINT,ID3D12Resource* resource,UINT64){auto& value=*static_cast<Contents*>(context);if(resource==value.expected)++value.count;},&contents,ready) || contents.count!=1)
        throw std::runtime_error("Unrelated descriptor metadata was lost at resize");
    check(chain->GetBuffer(0,IID_PPV_ARGS(&buffer)),"new buffer");
    const std::array<ID3D12Resource*,1> next{buffer.Get()};replay::seed(list.Get(),buffer.Get(),3,&present);buffer.Reset();
    // Stop publishing before resize: existing references still need retirement.
    replay::configure(false);
    if(const auto error=replay::retire_swapchain_buffers(next);!error.empty())throw std::runtime_error(error);
    check(chain->ResizeBuffers(2,128,128,DXGI_FORMAT_UNKNOWN,0),"resize after output stopped");
    check(device->GetDeviceRemovedReason(),"device health");
    continuation::registry.erase(list.Get());
    replay::configure(true);replay::retire_device(device.Get());replay::configure(false);
    std::cout<<"Pending source and cached tape independently reproduced DXGI_ERROR_INVALID_CALL; all aliases retired, unrelated recordings/metadata/storage preserved, stopped-output resize passed\n";
    return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
