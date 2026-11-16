#define NOMINMAX
#include "../src/compositor/d3d11_temporal_alignment.hpp"
#include "../src/compositor/d3d11_pair_renderer.hpp"
#include "../src/compositor/d3d11_capture_compositor.hpp"
#include "../src/compositor/d3d12_boundary_compositor.hpp"
#include "../src/compositor/d3d12_jitter_source.hpp"
#include "../src/compositor/temporal_alignment_shader.hpp"
#include "../src/core/comparison_selection.hpp"

#include <DirectXPackedVector.h>
#include <d3d12sdklayers.h>
#include <dxgi1_4.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <vector>

namespace
{
using Microsoft::WRL::ComPtr;
using pixel = std::array<DirectX::PackedVector::HALF, 4>;
constexpr UINT aw = 128, ah = 72, bw = 256, bh = 144;

void check(bool valid, const char *message)
{
    if (!valid) { std::cerr << message << '\n'; std::exit(EXIT_FAILURE); }
}
void check_hr(HRESULT result, const char *message) { check(SUCCEEDED(result), message); }

float red(const pixel &value) { return DirectX::PackedVector::XMConvertHalfToFloat(value[0]); }
pixel color(float value)
{
    return {DirectX::PackedVector::XMConvertFloatToHalf(value),
        DirectX::PackedVector::XMConvertFloatToHalf(value * 0.8F),
        DirectX::PackedVector::XMConvertFloatToHalf(value * 0.6F),
        DirectX::PackedVector::XMConvertFloatToHalf(1.0F)};
}
std::vector<pixel> input()
{
    std::vector<pixel> result(aw * ah);
    for (UINT y = 0; y < ah; ++y)
        for (UINT x = 0; x < aw; ++x)
            result[y * aw + x] = color(0.5F + 0.15F * std::sin(x * 0.17F) +
                0.12F * std::sin(y * 0.31F) + 0.1F * std::sin(x * 0.43F + y * 0.23F));
    return result;
}
float sample(const std::vector<pixel> &a, float x, float y)
{
    x = std::clamp(x, 0.0F, static_cast<float>(aw - 1));
    y = std::clamp(y, 0.0F, static_cast<float>(ah - 1));
    const UINT left = static_cast<UINT>(x), top = static_cast<UINT>(y);
    const UINT right = std::min(left + 1, aw - 1), bottom = std::min(top + 1, ah - 1);
    return std::lerp(std::lerp(red(a[top * aw + left]), red(a[top * aw + right]), x - left),
        std::lerp(red(a[bottom * aw + left]), red(a[bottom * aw + right]), x - left), y - top);
}
std::vector<pixel> output(const std::vector<pixel> &a, float dx, float dy)
{
    std::vector<pixel> result(bw * bh);
    for (UINT y = 0; y < bh; ++y)
        for (UINT x = 0; x < bw; ++x)
            result[y * bw + x] = color(sample(a, (x + 0.5F) * aw / bw - 0.5F + dx,
                (y + 0.5F) * ah / bh - 0.5F + dy));
    return result;
}
float difference(const std::vector<pixel> &left, const std::vector<pixel> &right)
{
    check(left.size() == right.size(), "Aligned output extent changed.");
    float error = 0;
    for (std::size_t index = 0; index < left.size(); ++index)
        error = std::max(error, std::abs(red(left[index]) - red(right[index])));
    return error;
}

ComPtr<ID3D11ShaderResourceView> texture11(ID3D11Device *device, UINT width, UINT height,
    const std::vector<pixel> &data)
{
    D3D11_TEXTURE2D_DESC desc = {};
    desc.Width = width; desc.Height = height;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    desc.Usage = D3D11_USAGE_IMMUTABLE; desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA initial = {data.data(), width * static_cast<UINT>(sizeof(pixel)), 0};
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> view;
    check_hr(device->CreateTexture2D(&desc, &initial, &texture), "DX11 input creation failed.");
    check_hr(device->CreateShaderResourceView(texture.Get(), nullptr, &view), "DX11 SRV creation failed.");
    return view;
}
std::vector<pixel> read11(ID3D11Device *device, ID3D11DeviceContext *context, ID3D11ShaderResourceView *view, UINT expected_width = bw, UINT expected_height = bh)
{
    ComPtr<ID3D11Resource> resource;
    ComPtr<ID3D11Texture2D> texture, staging;
    view->GetResource(&resource);
    check_hr(resource.As(&texture), "DX11 aligned view is not a texture.");
    D3D11_TEXTURE2D_DESC desc = {};
    texture->GetDesc(&desc);
    check(desc.Width == expected_width && desc.Height == expected_height, "DX11 output extent is incorrect.");
    desc.Usage = D3D11_USAGE_STAGING; desc.BindFlags = 0; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    check_hr(device->CreateTexture2D(&desc, nullptr, &staging), "DX11 staging failed.");
    context->CopyResource(staging.Get(), texture.Get());
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    check_hr(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "DX11 test readback failed.");
    std::vector<pixel> data(desc.Width * desc.Height);
    for (UINT row = 0; row < desc.Height; ++row)
        std::memcpy(data.data() + row * desc.Width, static_cast<const char *>(mapped.pData) + row * mapped.RowPitch,
            desc.Width * sizeof(pixel));
    context->Unmap(staging.Get(), 0);
    return data;
}

void STDMETHODCALLTYPE barrier(ID3D12GraphicsCommandList *c, UINT n, const D3D12_RESOURCE_BARRIER *b) { c->ResourceBarrier(n, b); }
void STDMETHODCALLTYPE pipeline(ID3D12GraphicsCommandList *c, ID3D12PipelineState *p) { c->SetPipelineState(p); }
void STDMETHODCALLTYPE heaps(ID3D12GraphicsCommandList *c, UINT n, ID3D12DescriptorHeap *const *h) { c->SetDescriptorHeaps(n, h); }
void STDMETHODCALLTYPE signature(ID3D12GraphicsCommandList *c, ID3D12RootSignature *s) { c->SetComputeRootSignature(s); }
void STDMETHODCALLTYPE table(ID3D12GraphicsCommandList *c, UINT n, D3D12_GPU_DESCRIPTOR_HANDLE h) { c->SetComputeRootDescriptorTable(n, h); }
void STDMETHODCALLTYPE constants(ID3D12GraphicsCommandList *c, UINT n, UINT count, const void *v, UINT offset) { c->SetComputeRoot32BitConstants(n, count, v, offset); }
void STDMETHODCALLTYPE dispatch(ID3D12GraphicsCommandList *c, UINT x, UINT y, UINT z) { c->Dispatch(x, y, z); }
void STDMETHODCALLTYPE copy_buffer(ID3D12GraphicsCommandList *c, ID3D12Resource *d, UINT64 o,
    ID3D12Resource *s, UINT64 p, UINT64 n) { c->CopyBufferRegion(d,o,s,p,n); }
void STDMETHODCALLTYPE copy_resource(ID3D12GraphicsCommandList *c, ID3D12Resource *d, ID3D12Resource *s) { c->CopyResource(d,s); }
HRESULT STDMETHODCALLTYPE signal(ID3D12CommandQueue *q, ID3D12Fence *f, UINT64 v) { return q->Signal(f,v); }
const twinmeleon::d3d12_boundary_command_api api = {barrier, pipeline, heaps, signature, table, constants, dispatch, copy_buffer};
const twinmeleon::d3d12_jitter_command_api jitter_api = {api,copy_buffer,copy_resource};

struct test12
{
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    UINT64 value = 0;
    explicit test12(bool software=false)
    {
        if(GetEnvironmentVariableW(L"TWINMELEON_TEST_D3D12_DRED",nullptr,0)!=0)
        {
            ComPtr<ID3D12DeviceRemovedExtendedDataSettings> settings;
            check_hr(D3D12GetDebugInterface(IID_PPV_ARGS(&settings)),"DX12 DRED settings unavailable.");
            settings->SetAutoBreadcrumbsEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
            settings->SetPageFaultEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
        }
        if(GetEnvironmentVariableW(L"TWINMELEON_TEST_D3D12_DEBUG",nullptr,0)!=0)
        {
            ComPtr<ID3D12Debug> debug;
            const auto result=D3D12GetDebugInterface(IID_PPV_ARGS(&debug));
            check_hr(result,"DX12 test debug layer unavailable.");
            debug->EnableDebugLayer();
            ComPtr<ID3D12Debug1> validation;
            check_hr(debug.As(&validation),"DX12 test GPU validation unavailable.");
            validation->SetEnableGPUBasedValidation(TRUE);
        }
        ComPtr<IDXGIAdapter> adapter;
        if(software){ComPtr<IDXGIFactory4> factory;check_hr(CreateDXGIFactory1(IID_PPV_ARGS(&factory)),"DX12 WARP factory failed.");check_hr(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)),"DX12 WARP adapter failed.");}
        check_hr(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)), "DX12 device failed.");
        D3D12_COMMAND_QUEUE_DESC desc = {};
        check_hr(device->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue)), "DX12 queue failed.");
        check_hr(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)), "DX12 allocator failed.");
        check_hr(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&list)), "DX12 list failed.");
        check_hr(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "DX12 fence failed.");
    }
    ComPtr<ID3D12Resource> buffer(UINT64 bytes, D3D12_HEAP_TYPE type, bool writable = false)
    {
        D3D12_HEAP_PROPERTIES heap = {}; heap.Type = type;
        D3D12_RESOURCE_DESC desc = {};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width = bytes;
        desc.Height = 1; desc.DepthOrArraySize = 1; desc.MipLevels = 1; desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if(writable) desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        ComPtr<ID3D12Resource> result;
        check_hr(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
            type == D3D12_HEAP_TYPE_UPLOAD ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COPY_DEST,
            nullptr, IID_PPV_ARGS(&result)), "DX12 test buffer failed.");
        return result;
    }
    ComPtr<ID3D12Resource> texture(UINT width, UINT height, bool writable)
    {
        D3D12_HEAP_PROPERTIES heap = {}; heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc = {};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; desc.Width = width; desc.Height = height;
        desc.DepthOrArraySize = 1; desc.MipLevels = 1; desc.SampleDesc.Count = 1;
        desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        if (writable) desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        ComPtr<ID3D12Resource> result;
        check_hr(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COMMON,
            nullptr, IID_PPV_ARGS(&result)), "DX12 texture failed.");
        return result;
    }
    void transition(ID3D12Resource *r, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER b = {}; b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
        list->ResourceBarrier(1, &b);
    }
    void submit(twinmeleon::d3d12_jitter_source *jitter = nullptr)
    {
        check_hr(list->Close(), "DX12 list close failed.");
        ID3D12CommandList *lists[] = {list.Get()}; queue->ExecuteCommandLists(1, lists);
        if(jitter) jitter->finish_submission(queue.Get(),1,lists,signal);
        check_hr(queue->Signal(fence.Get(), ++value), "DX12 test signal failed.");
        const HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        check(event != nullptr, "DX12 test event failed.");
        check_hr(fence->SetEventOnCompletion(value, event), "DX12 completion request failed.");
        check(WaitForSingleObject(event, 10000) == WAIT_OBJECT_0, "DX12 test GPU did not complete.");
        CloseHandle(event);
        if(FAILED(device->GetDeviceRemovedReason()))
        {
            ComPtr<ID3D12DeviceRemovedExtendedData1> dred;
            if(SUCCEEDED(device.As(&dred)))
            {
                D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT1 trace={};
                dred->GetAutoBreadcrumbsOutput1(&trace);
                for(auto *node=trace.pHeadAutoBreadcrumbNode;node;node=node->pNext)
                {
                    std::cerr<<"DRED completed="<<*node->pLastBreadcrumbValue<<" count="<<node->BreadcrumbCount<<'\n';
                    for(UINT i=0;i<node->BreadcrumbCount;++i) std::cerr<<i<<':'<<node->pCommandHistory[i]<<' ';
                    std::cerr<<'\n';
                }
                D3D12_DRED_PAGE_FAULT_OUTPUT1 page={}; dred->GetPageFaultAllocationOutput1(&page);
                std::cerr<<"DRED page="<<page.PageFaultVA<<'\n';
                for(auto *allocation=page.pHeadExistingAllocationNode;allocation;allocation=allocation->pNext)
                {
                    std::cerr<<"allocation type="<<allocation->AllocationType;
                    ComPtr<ID3D12Resource> r;
                    if(allocation->pObject && SUCCEEDED(const_cast<IUnknown *>(allocation->pObject)->QueryInterface(IID_PPV_ARGS(&r))))
                        std::cerr<<" VA="<<r->GetGPUVirtualAddress()<<" width="<<r->GetDesc().Width;
                    std::cerr<<'\n';
                }
                for(auto *allocation=page.pHeadRecentFreedAllocationNode;allocation;allocation=allocation->pNext)
                    std::cerr<<"freed type="<<allocation->AllocationType<<'\n';
            }
            check_hr(device->GetDeviceRemovedReason(),"DX12 fixture submission removed device.");
        }
        ComPtr<ID3D12InfoQueue> info;
        if(SUCCEEDED(device.As(&info)))
        {
            for(UINT64 i=0;i<info->GetNumStoredMessages();++i)
            {
                SIZE_T bytes=0; info->GetMessage(i,nullptr,&bytes);
                std::vector<std::byte> storage(bytes);
                auto *message=reinterpret_cast<D3D12_MESSAGE *>(storage.data());
                info->GetMessage(i,message,&bytes);
                std::cerr<<message->pDescription<<'\n';
            }
            info->ClearStoredMessages();
        }
        if(jitter) jitter->poll();
        check_hr(allocator->Reset(), "DX12 allocator reset failed.");
        check_hr(list->Reset(allocator.Get(), nullptr), "DX12 list reset failed.");
    }
    void upload(ID3D12Resource *texture, const std::vector<pixel> &data)
    {
        const auto desc = texture->GetDesc();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
        UINT64 size = 0; device->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &size);
        auto memory = buffer(size, D3D12_HEAP_TYPE_UPLOAD);
        void *mapped = nullptr;
        check_hr(memory->Map(0, nullptr, &mapped), "DX12 upload map failed.");
        for (UINT y = 0; y < desc.Height; ++y)
            std::memcpy(static_cast<char *>(mapped) + y * footprint.Footprint.RowPitch,
                data.data() + y * desc.Width, static_cast<std::size_t>(desc.Width) * sizeof(pixel));
        memory->Unmap(0, nullptr);
        transition(texture, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
        D3D12_TEXTURE_COPY_LOCATION target = {}; target.pResource = texture;
        D3D12_TEXTURE_COPY_LOCATION source = {}; source.pResource = memory.Get();
        source.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; source.PlacedFootprint = footprint;
        list->CopyTextureRegion(&target, 0, 0, 0, &source, nullptr);
        transition(texture, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);
        submit();
    }
    std::vector<pixel> read(ID3D12Resource *texture)
    {
        const auto desc = texture->GetDesc();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
        UINT64 size = 0; device->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &size);
        auto memory = buffer(size, D3D12_HEAP_TYPE_READBACK);
        transition(texture, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
        D3D12_TEXTURE_COPY_LOCATION source = {}; source.pResource = texture;
        D3D12_TEXTURE_COPY_LOCATION target = {}; target.pResource = memory.Get();
        target.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; target.PlacedFootprint = footprint;
        list->CopyTextureRegion(&target, 0, 0, 0, &source, nullptr);
        transition(texture, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);
        submit();
        void *mapped = nullptr; check_hr(memory->Map(0, nullptr, &mapped), "DX12 readback map failed.");
        std::vector<pixel> result(bw * bh);
        for (UINT row = 0; row < bh; ++row)
            std::memcpy(result.data() + row * bw, static_cast<char *>(mapped) + row * footprint.Footprint.RowPitch,
                bw * sizeof(pixel));
        memory->Unmap(0, nullptr);
        return result;
    }
};
} // namespace

void run_layout_animation_gpu_tests()
{
    using namespace twinmeleon;
    ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> context;
    check_hr(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context),"Animation DX11 WARP device failed.");
    d3d11_pair_renderer renderer;check(renderer.initialize(device.Get()),"Animation pixel shader initialization failed.");
    const std::vector<pixel> a_data(bw*bh,color(0.2F)),b_data(bw*bh,color(0.8F));
    auto a11=texture11(device.Get(),bw,bh,a_data),b11=texture11(device.Get(),bw,bh,b_data);
    D3D11_TEXTURE2D_DESC desc{};desc.Width=bw;desc.Height=bh;desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
    desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> out11;ComPtr<ID3D11RenderTargetView> target;ComPtr<ID3D11ShaderResourceView> view;
    check_hr(device->CreateTexture2D(&desc,nullptr,&out11),"Animation test surface failed.");
    check_hr(device->CreateRenderTargetView(out11.Get(),nullptr,&target),"Animation RTV failed.");
    check_hr(device->CreateShaderResourceView(out11.Get(),nullptr,&view),"Animation SRV failed.");
    test12 gpu(true);d3d12_boundary_compositor compositor;
    auto a12=gpu.texture(bw,bh,false),b12=gpu.texture(bw,bh,false),out12=gpu.texture(bw,bh,true);
    gpu.upload(a12.Get(),a_data);gpu.upload(b12.Get(),b_data);
    layout_animation_duration=1;
    const display_mode modes[]{display_mode::full_a,display_mode::full_b,display_mode::wipe,display_mode::side_by_side,display_mode::crop_side_by_side,
        display_mode::top_bottom,display_mode::crop_top_bottom,display_mode::crop_top_bottom_fill};
    for(const auto from:modes)for(const auto mode:modes) {
        if(from==mode)continue;
        layout_animator animator;animator.sample(player_pair_layout(from),0.5F,0.5F,float(bw)/bh,1,1,0);
        animator.sample(player_pair_layout(mode),0.5F,0.5F,float(bw)/bh,1,1,1);
        for(const float progress:{0.0F,0.25F,0.5F,0.75F,1.0F}) {
            const auto animation=animator.sample(player_pair_layout(mode),0.5F,0.5F,float(bw)/bh,1,1,1+progress);
            pair_render_settings settings;settings.layout=player_pair_layout(mode);settings.show_divider=false;settings.animation_override=&animation;
            check(renderer.render(context.Get(),target.Get(),a11.Get(),b11.Get(),bw,bh,settings),"Animated DX11 composition failed.");
            gpu.upload(out12.Get(),b_data);
            d3d12_boundary_settings settings12;settings12.mode=mode;settings12.show_divider=false;settings12.alignment_enabled=false;settings12.animation_override=&animation;
            check(compositor.compose_to(gpu.list.Get(),a12.Get(),b12.Get(),D3D12_RESOURCE_STATE_COMMON,out12.Get(),D3D12_RESOURCE_STATE_COMMON,settings12,api),"Animated DX12 composition failed.");
            gpu.submit();
            const auto image11=read11(device.Get(),context.Get(),view.Get()),image12=gpu.read(out12.Get());
            if(difference(image11,image12)>=0.002F) {
                for(size_t index=0;index<image11.size();++index)if(std::abs(red(image11[index])-red(image12[index]))>=0.002F) {
                    std::cerr<<"animation from="<<static_cast<unsigned>(from)<<" mode="<<static_cast<unsigned>(mode)<<" progress="<<progress<<" pixel="<<(index%bw)<<','<<(index/bw)<<" dx11="<<red(image11[index])<<" dx12="<<red(image12[index])<<" active="<<animation.active<<'\n';break;
                }
                check(false,"DX11 and DX12 animated bounds disagree.");
            }
            if(from==display_mode::full_a && mode==display_mode::full_b && progress==0.5F) {
                check(std::abs(red(image11[bh/2*bw+bw/4])-0.2F)<0.002F,"Full A/B animation is not a Wipe.");
                check(std::abs(red(image11[bh/2*bw+3*bw/4])-0.8F)<0.002F,"Full A/B animation changed B content.");
            }
            if(animation.active) {
                const auto& a=animation.current.lanes[0].destination;const auto& b=animation.current.lanes[1].destination;
                const float left=(std::max)(a[0],b[0]),top=(std::max)(a[1],b[1]);
                const float width=(std::min)(a[0]+a[2],b[0]+b[2])-left,height=(std::min)(a[1]+a[3],b[1]+b[3])-top;
                if(width>0 && height>0)for(UINT y=0;y<bh;++y)for(UINT x=0;x<bw;++x) {
                    const float u=(x+0.5F)/bw,v=(y+0.5F)/bh;
                    if(u<left || u>=left+width || v<top || v>=top+height)continue;
                    const bool use_a=animation.overlap==layout_overlap::prefer_a ||
                        (animation.overlap==layout_overlap::wipe && u<animation.divider) ||
                        (animation.overlap==layout_overlap::diagonal && (u-left)/width+(v-top)/height<1);
                    // Points exactly on the diagonal may round to either owner.
                    if(animation.overlap==layout_overlap::diagonal && std::abs((u-left)/width+(v-top)/height-1)<0.00001F)continue;
                    check(std::abs(red(image11[y*bw+x])-(use_a?0.2F:0.8F))<0.002F,"Animation overlap ownership violates the selected policy.");
                }
            }
        }
    }
    // Exercise the actual audience target sizes and its independent channel.
    pair_render_settings player;player.animation_channel=1;player.show_divider=false;player.layout=pair_layout::full_a;
    check(renderer.render(context.Get(),target.Get(),a11.Get(),b11.Get(),bw,bh,player),"Player animation seed failed.");
    player.layout=pair_layout::full_b;
    check(renderer.render(context.Get(),target.Get(),a11.Get(),b11.Get(),bw,bh,player),"Player animation start failed.");
    const auto player_frame=renderer.completed_layout(1);
    check(player_frame.active,"Player isolation check needs an active transition.");
    d3d11_capture_compositor audience;
    check(audience.initialize(device.Get()),"Audience animation initialization failed.");
    const auto output=[&](capture_layout layout) {
        audience.set_layout(layout);
        check(audience.compose(renderer,context.Get(),a11.Get(),b11.Get(),bw,bh,
            DXGI_FORMAT_R16G16B16A16_FLOAT,display_mode::full_a,0.5F,1),"Audience animation composition failed.");
        return renderer.completed_layout(2);
    };
    output(capture_layout::full_a);
    auto audience_frame=output(capture_layout::side_by_side);
    check(!audience_frame.active && audience_frame.progress==1,"Audience full SBS retained motion from a different aspect.");
    auto audience_pixels=read11(device.Get(),context.Get(),audience.frame().view,2*bw,bh);
    check(std::abs(red(audience_pixels[bh/2*(2*bw)+bw/2])-0.2F)<0.002F &&
        std::abs(red(audience_pixels[bh/2*(2*bw)+3*bw/2])-0.8F)<0.002F,"Audience aspect cut did not draw the new SBS endpoint.");
    audience_frame=output(capture_layout::top_bottom);
    check(!audience_frame.active && audience.frame().width==bw && audience.frame().height==2*bh,"Audience full TB retained motion from a different aspect.");
    audience_pixels=read11(device.Get(),context.Get(),audience.frame().view,bw,2*bh);
    check(std::abs(red(audience_pixels[bh/2*bw+bw/2])-0.2F)<0.002F &&
        std::abs(red(audience_pixels[3*bh/2*bw+bw/2])-0.8F)<0.002F,"Audience aspect cut did not draw the new TB endpoint.");
    output(capture_layout::crop_side_by_side);
    audience_frame=output(capture_layout::crop_top_bottom_fill);
    check(audience_frame.active,"Equal-aspect audience layouts lost their animation.");
    audience.set_layout(capture_layout::crop_side_by_side);
    check(audience.compose(renderer,context.Get(),a11.Get(),b11.Get(),2*bw,2*bh,
        DXGI_FORMAT_R16G16B16A16_FLOAT,display_mode::full_a,0.5F,2),"Proportional audience resize failed.");
    check(renderer.completed_layout(2).active,"Proportional audience resize lost its animation.");
    output(capture_layout::crop_top_bottom_fill);
    // Follow Player bypasses audience composition in the actual plugin path.
    audience.set_layout(capture_layout::follow_player);
    audience_frame=output(capture_layout::full_b);
    check(!audience_frame.active && audience_frame.progress==1 && audience_frame.to_layout==static_cast<unsigned>(pair_layout::full_b),
        "Audience re-entry from Follow Player reused an old transition.");
    audience_pixels=read11(device.Get(),context.Get(),audience.frame().view);
    check(std::abs(red(audience_pixels[bh/2*bw+bw/2])-0.8F)<0.002F,"Follow Player exit did not immediately show Full B.");
    audience_frame=output(capture_layout::full_a);
    check(audience_frame.active,"Normal audience transitions did not recover after leaving Follow Player.");
    audience_frame=output(capture_layout::follow_player);
    check(!audience_frame.active,"Entering a composed Follow Player route retained an independent transition.");
    audience_frame=output(capture_layout::full_b);
    check(!audience_frame.active,"Leaving a composed Follow Player route animated from the follower.");
    const auto& player_after=renderer.completed_layout(1);
    check(player_after.active==player_frame.active && player_after.progress==player_frame.progress &&
        player_after.from_layout==player_frame.from_layout && player_after.to_layout==player_frame.to_layout &&
        player_after.current.lanes[0].destination==player_frame.current.lanes[0].destination,
        "Audience canvas changes modified the player animation channel.");
    layout_animation_duration=0;
    // A/Native uses the plugin as the first image in every player layout.
    // Replay's Native/A resources are mapped at consumption, not reseeded.
    const auto ordered11=[&](unsigned side){return comparison_plugin_slot(1,side)<0?a11.Get():b11.Get();};
    const auto ordered12=[&](unsigned side){return comparison_plugin_slot(1,side)<0?a12.Get():b12.Get();};
    ID3D11ShaderResourceView* replay11[]{a11.Get(),b11.Get()};
    check(replay11[comparison_replay_side(1,0)]==ordered11(0) && replay11[comparison_replay_side(1,1)]==ordered11(1),
        "Post-effects replay order differs from the player pair.");
    for(const auto mode:modes) {
        pair_render_settings settings;settings.layout=player_pair_layout(mode);settings.show_divider=false;
        check(renderer.render(context.Get(),target.Get(),ordered11(0),ordered11(1),bw,bh,settings),"A/Native DX11 composition failed.");
        gpu.upload(out12.Get(),a_data);
        d3d12_boundary_settings settings12;settings12.mode=mode;settings12.show_divider=false;settings12.alignment_enabled=false;
        check(compositor.compose_to(gpu.list.Get(),ordered12(0),ordered12(1),D3D12_RESOURCE_STATE_COMMON,out12.Get(),D3D12_RESOURCE_STATE_COMMON,settings12,api),
            "A/Native DX12 composition failed.");
        gpu.submit();
        const auto image11=read11(device.Get(),context.Get(),view.Get()),image12=gpu.read(out12.Get());
        check(difference(image11,image12)<0.002F,"A/Native order differs between DX11 and DX12.");
        const bool vertical=mode==display_mode::top_bottom || mode==display_mode::crop_top_bottom || mode==display_mode::crop_top_bottom_fill;
        const auto first=vertical?bh/4*bw+bw/2:bh/2*bw+bw/4;
        const auto second=vertical?3*bh/4*bw+bw/2:bh/2*bw+3*bw/4;
        check(std::abs(red(image11[first])-(mode==display_mode::full_b?0.2F:0.8F))<0.002F,
            "First comparison region is not A.");
        check(std::abs(red(image11[second])-(mode==display_mode::full_a?0.8F:0.2F))<0.002F,
            "Second comparison region is not Native.");
    }
    for(const auto layout:{capture_layout::side_by_side,capture_layout::top_bottom}) {
        audience.set_layout(layout);
        check(audience.compose(renderer,context.Get(),ordered11(0),ordered11(1),bw,bh,DXGI_FORMAT_R16G16B16A16_FLOAT,
            display_mode::full_b,0.5F,3),"A/Native audience composition failed.");
        const auto frame=audience.frame();const auto image=read11(device.Get(),context.Get(),frame.view,frame.width,frame.height);
        const auto first=layout==capture_layout::side_by_side?bh/2*frame.width+bw/2:bh/2*bw+bw/2;
        const auto second=layout==capture_layout::side_by_side?bh/2*frame.width+3*bw/2:3*bh/2*bw+bw/2;
        check(std::abs(red(image[first])-0.8F)<0.002F && std::abs(red(image[second])-0.2F)<0.002F,
            "Audience did not retain A first and Native second.");
    }
    // Divider styles are a final shared DX11/On12 overlay, not scene content.
    for(unsigned scale=0;scale<=5;++scale) {
        const float background[]{0.1F,0.1F,0.1F,1};context->ClearRenderTargetView(target.Get(),background);
        pair_render_settings divider;divider.layout=pair_layout::divider_overlay;divider.split_position=0.5F;
        divider.show_divider=scale!=0;divider.divider_width_pixels=2.0F*scale;divider.divider_color={0.9F,0.2F,0.7F,1};
        check(renderer.render(context.Get(),target.Get(),nullptr,nullptr,bw,bh,divider),"Divider style render failed.");
        const auto result=read11(device.Get(),context.Get(),view.Get());unsigned colored=0;
        for(UINT x=0;x<bw;++x)if(std::abs(red(result[bh/2*bw+x])-0.9F)<0.002F)++colored;
        check(colored==2*scale,"Divider scale does not equal its physical pixel width.");
    }
}

void run_temporal_alignment_gpu_tests()
{
    if (GetEnvironmentVariableW(L"TWINMELEON_TEST_TEMPORAL_GPU", nullptr, 0) == 0) return;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    check_hr(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
        D3D11_SDK_VERSION, &device, nullptr, &context), "DX11 test device failed.");
    twinmeleon::d3d11_temporal_alignment align11;
    twinmeleon::d3d12_boundary_compositor align12;
    test12 gpu12;
    const auto a_data = input();
    auto a11 = texture11(device.Get(), aw, ah, a_data);
    auto a12 = gpu12.texture(aw, ah, false);
    auto b12 = gpu12.texture(bw, bh, true);
    auto aligned12 = gpu12.texture(bw, bh, true);
    gpu12.upload(a12.Get(), a_data);
    for (const auto shift : {std::array<float, 2>{0.25F, -0.375F}, {0.0F, 0.0F}})
    {
        const auto b_data = output(a_data, shift[0], shift[1]);
        auto b11 = texture11(device.Get(), bw, bh, b_data);
        gpu12.upload(b12.Get(), b_data);
        for (const auto mode : twinmeleon::temporal_jitter_modes)
        {
            const auto flags = twinmeleon::temporal_jitter_axis_flip_for(mode);
            ComPtr<ID3D11ShaderResourceView> aligned11;
            check(align11.normalize(context.Get(), a11.Get(), b11.Get(), mode, aligned11), "DX11 normalization failed.");
            const twinmeleon::d3d12_boundary_settings settings = {twinmeleon::display_mode::full_a, 0.5F, false,
                flags.automatic, flags.enabled, flags.x, flags.y};
            check(align12.compose_to(gpu12.list.Get(), a12.Get(), b12.Get(), D3D12_RESOURCE_STATE_COMMON,
                aligned12.Get(), D3D12_RESOURCE_STATE_COMMON, settings, api), "DX12 normalization failed.");
            gpu12.submit();
            const auto result11 = read11(device.Get(), context.Get(), aligned11.Get());
            const auto result12 = gpu12.read(aligned12.Get());
            const float dx = flags.enabled ? shift[0] * (flags.x ? -1.0F : 1.0F) : 0.0F;
            const float dy = flags.enabled ? shift[1] * (flags.y ? -1.0F : 1.0F) : 0.0F;
            const auto expected = output(a_data, dx, dy);
            check(difference(result11, result12) < 0.001F, "DX11/DX12 estimates or application differ.");
            check(difference(result11, expected) < 0.002F, "Alignment sign/zero/automatic result is incorrect.");

            // Normalized A is the writeback input. Disabling estimation here
            // must neither shift it twice nor change the untouched right half.
            auto writeback = settings;
            writeback.mode = twinmeleon::display_mode::wipe;
            writeback.alignment_enabled = false;
            check(align12.compose(gpu12.list.Get(), aligned12.Get(), b12.Get(), D3D12_RESOURCE_STATE_COMMON,
                writeback, api), "DX12 aligned writeback failed.");
            gpu12.submit();
            const auto composed = gpu12.read(b12.Get());
            auto expected_wipe = b_data;
            for (UINT y = 0; y < bh; ++y)
                std::copy_n(expected.data() + y * bw, bw / 2, expected_wipe.data() + y * bw);
            check(difference(composed, expected_wipe) < 0.002F, "Aligned A was shifted twice or B was changed.");
            gpu12.upload(b12.Get(), b_data);
        }
    }
    // A supplied real-constant result must bypass the image grid search. B's
    // content is deliberately unrelated so accidentally running it will fail.
    D3D11_BUFFER_DESC vector_desc = {};
    vector_desc.ByteWidth = 16; vector_desc.Usage = D3D11_USAGE_DEFAULT;
    vector_desc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    vector_desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    vector_desc.StructureByteStride = 4;
    const std::array<UINT, 4> external_vector = {std::bit_cast<UINT>(0.25F),
        std::bit_cast<UINT>(-0.375F), 1, 0};
    D3D11_SUBRESOURCE_DATA vector_data = {external_vector.data(), 0, 0};
    ComPtr<ID3D11Buffer> vector_buffer;
    check_hr(device->CreateBuffer(&vector_desc, &vector_data, &vector_buffer), "External vector creation failed.");
    const auto unrelated_b = texture11(device.Get(), bw, bh, std::vector<pixel>(bw * bh, color(0.9F)));
    gpu12.upload(b12.Get(),std::vector<pixel>(bw * bh,color(0.9F)));
    for (const auto mode : twinmeleon::temporal_jitter_modes)
    {
        ComPtr<ID3D11ShaderResourceView> corrected;
        check(align11.normalize(context.Get(), a11.Get(), unrelated_b.Get(), mode, corrected,
            vector_buffer.Get(), true), "Constant-driven normalization failed.");
        const auto flags = twinmeleon::temporal_jitter_axis_flip_for(mode);
        const auto expected = output(a_data, flags.enabled ? (flags.x ? -0.25F : 0.25F) : 0,
            flags.enabled ? (flags.y ? 0.375F : -0.375F) : 0);
        check(difference(read11(device.Get(), context.Get(), corrected.Get()), expected) < 0.002F,
            "Constant-driven sampling used image inference, wrong signs or applied the shift twice.");
        auto vector12=gpu12.buffer(16,D3D12_HEAP_TYPE_DEFAULT,true);
        auto upload12=gpu12.buffer(16,D3D12_HEAP_TYPE_UPLOAD);
        void *mapped=nullptr;
        check_hr(upload12->Map(0,nullptr,&mapped),"DX12 external vector upload failed.");
        std::memcpy(mapped,external_vector.data(),16); upload12->Unmap(0,nullptr);
        gpu12.list->CopyBufferRegion(vector12.Get(),0,upload12.Get(),0,16);
        gpu12.transition(vector12.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        const twinmeleon::d3d12_boundary_settings supplied={twinmeleon::display_mode::full_a,0.5F,false,
            flags.automatic,flags.enabled,flags.x,flags.y,true,vector12.Get()};
        check(align12.compose_to(gpu12.list.Get(),a12.Get(),b12.Get(),D3D12_RESOURCE_STATE_COMMON,
            aligned12.Get(),D3D12_RESOURCE_STATE_COMMON,supplied,api),"DX12 supplied constant normalization failed.");
        gpu12.submit();
        check(difference(gpu12.read(aligned12.Get()),expected)<0.002F,
            "DX12 supplied-vector normalization used image inference, wrong signs or a double shift.");
    }
    // Independent pixel-space rectangles detect squeezing, wrong crop and a
    // second resample. A and B deliberately have different extents and colors.
    using namespace twinmeleon;
    auto gradient=[](UINT w,UINT h,float base) {
        std::vector<pixel> values(w*h);
        for(UINT y=0;y<h;++y)for(UINT x=0;x<w;++x)
            values[y*w+x]=color(base+0.1F*(x+0.5F)/w+0.1F*(y+0.5F)/h);
        return values;
    };
    const auto ga=gradient(aw,ah,0.2F), gb=gradient(bw,bh,0.6F);
    auto ga11=texture11(device.Get(),aw,ah,ga), gb11=texture11(device.Get(),bw,bh,gb);
    gpu12.upload(a12.Get(),ga);gpu12.upload(b12.Get(),gb);
    d3d11_pair_renderer renderer;
    d3d11_capture_compositor capture;
    check(renderer.initialize(device.Get()) && capture.initialize(device.Get()),"DX11 layout renderer initialization failed.");
    capture.set_divider_enabled(false);
    const std::array modes={display_mode::full_a,display_mode::full_b,display_mode::wipe,
        display_mode::side_by_side,display_mode::top_bottom,display_mode::crop_side_by_side,display_mode::crop_top_bottom_fill,display_mode::crop_top_bottom};
    for(const float crop_position:{0.0F,0.3F,0.5F,1.0F}) for(const auto mode:modes) {
        capture.set_layout(capture_layout::follow_player);
        check(capture.compose(renderer,context.Get(),ga11.Get(),gb11.Get(),bw,bh,
            DXGI_FORMAT_R16G16B16A16_FLOAT,mode,0.5F,1,crop_position),"DX11 player layout failed.");
        const auto pixels11=read11(device.Get(),context.Get(),capture.frame().view);
        d3d12_boundary_settings settings;
        settings.mode=mode;settings.show_divider=false;settings.alignment_enabled=settings.automatic_alignment=false;
        settings.crop_position=crop_position;
        // Full B deliberately preserves the caller's existing output surface.
        if(mode==display_mode::full_b)gpu12.upload(aligned12.Get(),gb);
        check(align12.compose_to(gpu12.list.Get(),a12.Get(),b12.Get(),D3D12_RESOURCE_STATE_COMMON,
            aligned12.Get(),D3D12_RESOURCE_STATE_COMMON,settings,api),"DX12 player layout failed.");
        gpu12.submit();
        const auto pixels12=gpu12.read(aligned12.Get());
        std::vector<pixel> expected(bw*bh,color(0));
        for(UINT y=0;y<bh;++y)for(UINT x=0;x<bw;++x) {
            const float px=x+0.5F,py=y+0.5F;
            float u=px/bw,v=py/bh;
            bool a=mode==display_mode::full_a,visible=true;
            switch(mode) {
            case display_mode::side_by_side:
                visible=py>=36 && py<108;a=px<128;
                u=(a?px:px-128)/128;v=(py-36)/72;break;
            case display_mode::top_bottom:
                visible=px>=64 && px<192;a=py<72;
                u=(px-64)/128;v=(a?py:py-72)/72;break;
            case display_mode::crop_side_by_side:
                a=px<128;u=0.5F*crop_position+(a?px:px-128)/256;break;
            case display_mode::crop_top_bottom_fill:
                a=py<72;v=0.5F*crop_position+(a?py:py-72)/144;break;
            case display_mode::crop_top_bottom:
                visible=px>=87.5F && px<168.5F;a=py<72;
                u=0.5F+(px-128)/128+(crop_position-0.5F)*(1-81.0F/128);v=(a?py:py-72)/72;break;
            case display_mode::wipe:a=px<128;break;
            default:break;
            }
            if(visible) {
                const float w=a?static_cast<float>(aw):static_cast<float>(bw);
                const float h=a?static_cast<float>(ah):static_cast<float>(bh);
                u=std::clamp(u,0.5F/w,1-0.5F/w);v=std::clamp(v,0.5F/h,1-0.5F/h);
                expected[y*bw+x]=color((a?0.2F:0.6F)+0.1F*u+0.1F*v);
            }
        }
        if(difference(pixels11,expected)>=0.002F || difference(pixels12,expected)>=0.002F) {
            for(std::size_t i=0;i<expected.size();++i)if(std::abs(red(pixels11[i])-red(expected[i]))>=0.002F || std::abs(red(pixels12[i])-red(expected[i]))>=0.002F) {
                std::cerr<<"Layout mode "<<static_cast<unsigned>(mode)<<" at "<<i%bw<<","<<i/bw
                    <<" expected "<<red(expected[i])<<" DX11 "<<red(pixels11[i])<<" DX12 "<<red(pixels12[i])<<'\n';break;
            }
        }
        check(difference(pixels11,expected)<0.002F,"DX11 player layout scale/crop/letterbox pixels are incorrect.");
        check(difference(pixels12,expected)<0.002F,"DX12 player layout scale/crop/letterbox pixels are incorrect.");
        check(difference(pixels11,pixels12)<0.002F,"DX11/DX12 player layout pixels differ.");
        // A downstream game pass has already produced a full display-space
        // scene. A late host may change its lane region, but must not crop or
        // shrink that scene again, or erase the HUD in letterbox margins.
        settings.inputs_in_display_space=true;
        gpu12.upload(aligned12.Get(),gb);
        check(align12.compose_to(gpu12.list.Get(),a12.Get(),b12.Get(),D3D12_RESOURCE_STATE_COMMON,
            aligned12.Get(),D3D12_RESOURCE_STATE_COMMON,settings,api),"DX12 display-space lane update failed.");
        gpu12.submit();
        auto expected_display=gb;
        for(UINT y=0;y<bh;++y)for(UINT x=0;x<bw;++x) {
            if(red(expected[y*bw+x])>0 && red(expected[y*bw+x])<0.5F) {
                const float u=std::clamp((x+0.5F)/bw,0.5F/aw,1-0.5F/aw);
                const float v=std::clamp((y+0.5F)/bh,0.5F/ah,1-0.5F/ah);
                expected_display[y*bw+x]=color(0.2F+0.1F*u+0.1F*v);
            }
        }
        check(difference(gpu12.read(aligned12.Get()),expected_display)<0.002F,
            "Late lane update reapplied layout UVs or erased downstream HUD margins.");
    }
    struct extent_case {capture_layout layout;UINT w,h;};
    const extent_case extents[]={{capture_layout::full_a,bw,bh},{capture_layout::full_b,bw,bh},
        {capture_layout::wipe,bw,bh},{capture_layout::side_by_side,2*bw,bh},
        {capture_layout::top_bottom,bw,2*bh},{capture_layout::crop_side_by_side,bw,bh},
        {capture_layout::crop_top_bottom_fill,bw,bh},{capture_layout::crop_top_bottom,bh,bh*16/9}};
    for(const float crop_position:{0.0F,0.3F,0.5F,1.0F}) for(const auto entry:extents) {
        capture.set_layout(entry.layout);
        check(capture.compose(renderer,context.Get(),ga11.Get(),gb11.Get(),bw,bh,
            DXGI_FORMAT_R16G16B16A16_FLOAT,display_mode::side_by_side,0.5F,2,crop_position),"Audience layout failed.");
        check(capture.frame().width==entry.w && capture.frame().height==entry.h,
            "Audience layout lost its original combination resolution.");
        const auto pixels=read11(device.Get(),context.Get(),capture.frame().view,entry.w,entry.h);
        const float center=red(pixels[(entry.h/2)*entry.w+entry.w/2]);
        if(entry.layout==capture_layout::full_a)check(center>0.29F&&center<0.31F,"Audience Full A was mapped to another layout.");
        if(entry.layout==capture_layout::full_b)check(center>0.69F&&center<0.71F,"Audience Full B was mapped to another layout.");
        // The ordinary audience crop must preserve both lane centers and
        // remove only each image's top/bottom quarters, without squeezing it.
        if(entry.layout==capture_layout::crop_top_bottom_fill && crop_position==0.5F) {
            check(std::abs(red(pixels[0])-0.2259F)<0.002F,"Audience upper crop edge is not centered.");
            check(std::abs(red(pixels[(bh/2)*bw])-0.6257F)<0.002F,"Audience lower lane crop edge is not centered.");
            check(std::abs(red(pixels[(bh/4)*bw+bw/2])-0.3005F)<0.002F &&
                std::abs(red(pixels[(3*bh/4)*bw+bw/2])-0.7005F)<0.002F,"Audience A/B centers moved.");
        }
        if(entry.layout==capture_layout::crop_side_by_side || entry.layout==capture_layout::crop_top_bottom_fill || entry.layout==capture_layout::crop_top_bottom) {
            for(UINT y=0;y<entry.h;++y)for(UINT x=0;x<entry.w;++x) {
                const bool side=entry.layout==capture_layout::crop_side_by_side;
                const bool a=side?x<entry.w/2:y<entry.h/2;
                float u=(x+0.5F)/entry.w,v=(y+0.5F)/entry.h;
                if(side)u=0.5F*crop_position+((a?x:x-entry.w/2)+0.5F)/entry.w;
                else {
                    v=((a?y:y-entry.h/2)+0.5F)/(entry.h/2);
                    if(entry.layout==capture_layout::crop_top_bottom_fill)v=0.5F*crop_position+v*0.5F;
                    else u=crop_position*(1-81.0F/128)+u*(81.0F/128);
                }
                const float w=a?static_cast<float>(aw):static_cast<float>(bw),h=a?static_cast<float>(ah):static_cast<float>(bh);
                u=std::clamp(u,0.5F/w,1-0.5F/w);v=std::clamp(v,0.5F/h,1-0.5F/h);
                check(std::abs(red(pixels[y*entry.w+x])-((a?0.2F:0.6F)+0.1F*u+0.1F*v))<0.002F,"Audience crop travel did not reach the source edges or affected the wrong axis.");
            }
        }
    }
    // Publishing a scene may only change alpha. Include the actual 2-bit
    // capture format and floating HDR values; the later normal draws also
    // verify that the alpha-only blend state does not leak into composition.
    for (const auto format : {DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_FORMAT_R16G16B16A16_FLOAT})
    {
        constexpr UINT width = 4, height = 2;
        const UINT stride = format == DXGI_FORMAT_R10G10B10A2_UNORM ? 4 : sizeof(pixel);
        std::vector<std::byte> initial(width * height * stride);
        for (UINT i = 0; i < width * height; ++i)
        {
            if (stride == 4)
            {
                const UINT value = (101 + i * 13) | ((303 + i * 17) << 10) |
                    ((707 + i * 19) << 20) | ((i % 4) << 30);
                std::memcpy(initial.data() + i * stride, &value, stride);
            }
            else
            {
                auto value = color(2.0F + 0.125F * i);
                value[3] = DirectX::PackedVector::XMConvertFloatToHalf((i % 4) / 3.0F);
                std::memcpy(initial.data() + i * stride, value.data(), stride);
            }
        }
        D3D11_TEXTURE2D_DESC desc = {};
        desc.Width = width; desc.Height = height;
        desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.Format = format; desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET;
        const D3D11_SUBRESOURCE_DATA data = {initial.data(), width * stride, 0};
        ComPtr<ID3D11Texture2D> target, staging;
        ComPtr<ID3D11RenderTargetView> rtv;
        check_hr(device->CreateTexture2D(&desc, &data, &target), "Opaque audience target creation failed.");
        check_hr(device->CreateRenderTargetView(target.Get(), nullptr, &rtv), "Opaque audience RTV creation failed.");
        check(renderer.render(context.Get(), rtv.Get(), nullptr, nullptr, width, height,
            {pair_layout::opaque_alpha}), "Opaque audience publish pass failed.");
        desc.Usage = D3D11_USAGE_STAGING; desc.BindFlags = 0; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        check_hr(device->CreateTexture2D(&desc, nullptr, &staging), "Opaque audience staging creation failed.");
        context->CopyResource(staging.Get(), target.Get());
        D3D11_MAPPED_SUBRESOURCE mapped = {};
        check_hr(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Opaque audience readback failed.");
        for (UINT y = 0; y < height; ++y) for (UINT x = 0; x < width; ++x)
        {
            const auto *before = initial.data() + (y * width + x) * stride;
            const auto *after = static_cast<const std::byte *>(mapped.pData) + y * mapped.RowPitch + x * stride;
            if (stride == 4)
            {
                UINT old_value = 0, new_value = 0;
                std::memcpy(&old_value, before, 4); std::memcpy(&new_value, after, 4);
                check((old_value & 0x3FFFFFFFU) == (new_value & 0x3FFFFFFFU), "Opaque audience changed packed RGB.");
                check((new_value >> 30) == 3, "Opaque audience retained transparent 2-bit alpha.");
            }
            else
            {
                pixel value = {};
                std::memcpy(value.data(), after, sizeof(value));
                check(std::memcmp(before, after, 6) == 0, "Opaque audience changed floating HDR RGB.");
                check(DirectX::PackedVector::XMConvertHalfToFloat(value[3]) == 1.0F,
                    "Opaque audience retained transparent floating alpha.");
            }
        }
        context->Unmap(staging.Get(), 0);
    }
    std::cout << "Audience alpha GPU: 2-bit UNORM and floating HDR alpha=1, RGB bit-exact.\n";
    // Composition must preserve both lanes' original HDR color values.
    const auto raw_a=texture11(device.Get(),bw,bh,std::vector<pixel>(bw*bh,color(0.2F)));
    const auto raw_b=texture11(device.Get(),bw,bh,std::vector<pixel>(bw*bh,color(1.2F)));
    capture.set_layout(capture_layout::side_by_side);
    check(capture.compose(renderer,context.Get(),raw_a.Get(),raw_b.Get(),bw,bh,
        DXGI_FORMAT_R16G16B16A16_FLOAT,display_mode::wipe,0.5F,3),"Raw audience composition failed.");
    const auto raw_pixels=read11(device.Get(),context.Get(),capture.frame().view,2*bw,bh);
    check(std::abs(red(raw_pixels[bw/2])-0.2F)<0.001F && std::abs(red(raw_pixels[bw+bw/2])-1.2F)<0.001F,
        "Audience composition changed or clipped original lane colors.");
    std::cout << "Layout GPU: eight player layouts match DX11/DX12 pixel-space expectations at crop 0/0.3/0.5/1; eight audience extents and crop travel preserved.\n";
    std::cout << "Temporal GPU: DX11/DX12 six modes, unequal extents, jitter/no-jitter and single writeback passed.\n";
}

void run_d3d12_jitter_constant_gpu_tests()
{
    using namespace twinmeleon;
    if(GetEnvironmentVariableW(L"TWINMELEON_TEST_TEMPORAL_GPU",nullptr,0)==0) return;
    test12 gpu;
    auto image=gpu.texture(aw,ah,false);
    auto constant_buffer=gpu.buffer(256,D3D12_HEAP_TYPE_UPLOAD);
    constexpr std::array<std::array<float,2>,8> sequence={{{-.375F,.125F},{.25F,-.375F},{-.125F,.25F},{.375F,-.125F},
        {-.25F,.375F},{.125F,-.25F},{-.5F,0},{0,-.5F}}};
    // These exercise only the API executor difference. The real-variable search,
    // three-frame discovery and independent-sign selector are the shared core.
    for(const UINT source_kind:{0U,1U,2U}) for(const bool jitter:{true,false})
    {
        const bool root_constants=source_kind==1;
        d3d12_jitter_source source;
        check(!source.request_calibration(),"Disabled DX12 source armed a calibration.");
        source.set_enabled(true);
        check(source.request_calibration(),"DX12 calibration did not arm.");
        UINT frame=1;
        std::array<float,4> last={};
        const jitter_constant_binding binding={0,root_constants?3U:1U,0,16,0,12345};
        for(;frame<400 && source.busy();++frame)
        {
            const auto shift=sequence[frame%sequence.size()];
            last={shift[0],-shift[1],10,20};
            std::vector<pixel> pixels(aw*ah);
            for(UINT y=0;y<ah;++y) for(UINT x=0;x<aw;++x)
            {
                const float px=static_cast<float>(x)+(jitter?shift[0]:0);
                const float py=static_cast<float>(y)+(jitter?shift[1]:0);
                pixels[y*aw+x]=color(.5F+.2F*std::sin(px*.17F)+.15F*std::sin(py*.27F)+.1F*std::sin(px*.23F+py*.31F));
            }
            gpu.upload(image.Get(),pixels);
            // The fixture owns its commands' source even while asynchronous
            // preparation makes the observer skip this frame. Keep it alive
            // through submit; ownership cannot depend on the observer copying.
            ComPtr<ID3D12Resource> device_constant;
            if(root_constants)
            {
                const std::array<float,4> superseded={.6F,.6F,10,20};
                source.observe_values(gpu.list.Get(),frame,binding,std::as_bytes(std::span(superseded)),jitter_api);
                source.observe_values(gpu.list.Get(),frame,binding,std::as_bytes(std::span(last)),jitter_api);
            }
            else
            {
                void *data=nullptr; D3D12_RANGE empty={};
                check_hr(constant_buffer->Map(0,&empty,&data),"DX12 fixture CB map failed.");
                std::memcpy(data,last.data(),sizeof(last)); constant_buffer->Unmap(0,nullptr);
                if(source_kind==2)
                {
                    // DX12-only storage difference: a Default-heap CB requires
                    // the observed state, copied and restored on this list.
                    device_constant=gpu.buffer(256,D3D12_HEAP_TYPE_DEFAULT);
                    gpu.list->CopyBufferRegion(device_constant.Get(),0,constant_buffer.Get(),0,256);
                    gpu.transition(device_constant.Get(),D3D12_RESOURCE_STATE_COPY_DEST,
                        D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
                    source.observe_binding(gpu.list.Get(),frame,binding,device_constant.Get(),0,jitter_api,
                        D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
                }
                else source.observe_binding(gpu.list.Get(),frame,binding,constant_buffer.Get(),0,jitter_api);
            }
            source.freeze(gpu.list.Get(),frame,jitter_api);
            auto *pending_vector=source.evaluate_pair(gpu.list.Get(),frame,image.Get(),temporal_jitter_compensation_mode::automatic,jitter_api);
            if(source.busy()) check(pending_vector==nullptr,"DX12 pending calibration applied a vector.");
            gpu.submit(&source);
        }
        std::cout<<source.status()<<'\n';
        check(!source.busy(),"DX12 actual submission completion did not finish calibration.");
        if(!jitter) { check(source.rule()==nullptr,"DX12 stable input falsely enabled jitter correction."); continue; }
        const auto *rule=source.rule();
        check(rule && rule->candidate.byte_offset==0 && rule->flip_x && !rule->flip_y,
            "DX12 shared temporal search lost the real variable or independent signs.");
        source.observe_values(gpu.list.Get(),frame,binding,std::as_bytes(std::span(last)),jitter_api);
        source.freeze(gpu.list.Get(),frame,jitter_api);
        auto *vector=source.evaluate_pair(gpu.list.Get(),frame,image.Get(),temporal_jitter_compensation_mode::automatic,jitter_api);
        check(vector!=nullptr,"DX12 chosen constant did not provide a current vector.");
        auto readback=gpu.buffer(16,D3D12_HEAP_TYPE_READBACK);
        gpu.transition(vector,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
        gpu.list->CopyBufferRegion(readback.Get(),0,vector,0,16);
        gpu.transition(vector,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        gpu.submit(&source);
        void *data=nullptr; check_hr(readback->Map(0,nullptr,&data),"DX12 vector metadata map failed.");
        const auto *v=static_cast<const UINT *>(data);
        check(std::abs(std::bit_cast<float>(v[0])+last[0])<.00001F &&
            std::abs(std::bit_cast<float>(v[1])-last[1])<.00001F && v[2]==1,
            "DX12 online vector differs from the selected constant/signs.");
        readback->Unmap(0,nullptr);
        source.freeze(gpu.list.Get(),++frame,jitter_api);
        check(source.evaluate_pair(gpu.list.Get(),frame,image.Get(),temporal_jitter_compensation_mode::automatic,jitter_api)==nullptr,
            "DX12 missing binding reused a stale vector.");
        // Unsubmitted recordings can be reset; submitted ones retire by fence.
        source.observe_values(gpu.list.Get(),++frame,binding,std::as_bytes(std::span(last)),jitter_api);
        check_hr(gpu.list->Close(),"DX12 discarded fixture close failed.");
        check_hr(gpu.list->Reset(gpu.allocator.Get(),nullptr),"DX12 discarded fixture reset failed.");
        source.discard_recording(gpu.list.Get()); source.poll();
    }
    std::cout<<"DX12 Upload/Default CBV and root-constant snapshots, shared four-sign scoring, Zero and stale-binding tests passed.\n";
}
