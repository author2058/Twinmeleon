#include "d3d11_pair_renderer.hpp"
#include "pair_layout_shader.hpp"
#include <string>

#include <d3dcompiler.h>

#include <array>
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace
{
constexpr std::array<std::size_t, 7> observed_context_vtable_slots = {
    8, 33, 58, 67, 68, 69, 71,
};

constexpr char vertex_shader_source[] = R"hlsl(
struct VSOutput
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

VSOutput main(uint vertex_id : SV_VertexID)
{
    VSOutput output;
    output.uv = float2((vertex_id << 1) & 2, vertex_id & 2);
    output.position = float4(output.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return output;
}
)hlsl";

const std::string pixel_shader_storage = std::string(R"hlsl(
Texture2D<float4> texture_a : register(t0);
Texture2D<float4> texture_b : register(t1);
SamplerState linear_clamp : register(s0);

cbuffer Settings : register(b0)
{
    uint layout;
    float split_position;
    float divider_width_uv;
    uint show_divider;
    float2 crop_scale;
    float target_aspect;
    float crop_position;
    uint custom_layout;
    uint layout_overlap;
    uint2 layout_padding;
    float4 a_dest,a_source,b_dest,b_source;
    float4 divider_color;
};
)hlsl") + twinmeleon::pair_layout_shader_source + R"hlsl(
float2 centered_crop(float2 local_uv)
{
    return 0.5 + (local_uv - 0.5) * crop_scale;
}

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    // RGB is protected by the alpha-only write mask. Scene/intermediate
    // resources and native UI textures retain their original alpha.
    if (layout == 13) return float4(0.0, 0.0, 0.0, 1.0);
    if (layout == 7)
    {
        if (show_divider != 0 && abs(uv.x - split_position) <= divider_width_uv * 0.5)
            return divider_color;
        discard;
    }

    if (layout == 2 && show_divider != 0 && abs(uv.x - split_position) <= divider_width_uv * 0.5)
        return divider_color;
    bool use_a, visible;
    // HLSL may evaluate both operands of ?:; both helpers write out-arguments.
    // A real branch keeps the inactive endpoint from overwriting lane selection.
    if(custom_layout!=0)uv=animated_pair_uv(uv,a_dest,a_source,b_dest,b_source,layout_overlap,split_position,use_a,visible);
    else uv=pair_layout_uv(layout,uv,target_aspect,crop_scale,split_position,crop_position,use_a,visible);
    if (!visible) return float4(0.0, 0.0, 0.0, 1.0);
    return use_a ? texture_a.SampleLevel(linear_clamp, uv, 0.0)
                 : texture_b.SampleLevel(linear_clamp, uv, 0.0);
}
)hlsl";
const char *const pixel_shader_source = pixel_shader_storage.c_str();

bool compile_shader(const char *source, const char *entry_point, const char *target,
    Microsoft::WRL::ComPtr<ID3DBlob> &bytecode)
{
    Microsoft::WRL::ComPtr<ID3DBlob> errors;
    const HRESULT result = D3DCompile(
        source,
        std::strlen(source),
        "Twinmeleon embedded pair renderer",
        nullptr,
        nullptr,
        entry_point,
        target,
        D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3,
        0,
        &bytecode,
        &errors);

    if (FAILED(result) && errors != nullptr)
        OutputDebugStringA(static_cast<const char *>(errors->GetBufferPointer()));

    return SUCCEEDED(result);
}

struct renderer_constants
{
    std::uint32_t layout;
    float split_position;
    float divider_width_uv;
    std::uint32_t show_divider;
    float crop_scale_x;
    float crop_scale_y;
    float target_aspect;
    float crop_position;
    std::uint32_t custom_layout;
    std::uint32_t layout_overlap;
    std::array<std::uint32_t,2> layout_padding;
    twinmeleon::layout_geometry geometry;
    std::array<float,4> divider_color;
};
static_assert(sizeof(renderer_constants) == 128);
} // namespace

namespace twinmeleon
{
bool d3d11_pair_renderer::initialize(ID3D11Device *device)
{
    reset();
    if (device == nullptr)
        return false;

    Microsoft::WRL::ComPtr<ID3DBlob> vertex_bytecode;
    Microsoft::WRL::ComPtr<ID3DBlob> pixel_bytecode;
    if (!compile_shader(vertex_shader_source, "main", "vs_5_0", vertex_bytecode) ||
        !compile_shader(pixel_shader_source, "main", "ps_5_0", pixel_bytecode))
        return false;

    if (FAILED(device->CreateVertexShader(
            vertex_bytecode->GetBufferPointer(),
            vertex_bytecode->GetBufferSize(),
            nullptr,
            &vertex_shader_)) ||
        FAILED(device->CreatePixelShader(
            pixel_bytecode->GetBufferPointer(),
            pixel_bytecode->GetBufferSize(),
            nullptr,
            &pixel_shader_)))
        return false;

    D3D11_BUFFER_DESC constant_desc = {};
    constant_desc.ByteWidth = sizeof(renderer_constants);
    constant_desc.Usage = D3D11_USAGE_DYNAMIC;
    constant_desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    constant_desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device->CreateBuffer(&constant_desc, nullptr, &constants_)))
        return false;

    D3D11_SAMPLER_DESC sampler_desc = {};
    sampler_desc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler_desc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_desc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_desc.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(device->CreateSamplerState(&sampler_desc, &sampler_)))
        return false;

    D3D11_RASTERIZER_DESC rasterizer_desc = {};
    rasterizer_desc.FillMode = D3D11_FILL_SOLID;
    rasterizer_desc.CullMode = D3D11_CULL_NONE;
    rasterizer_desc.DepthClipEnable = TRUE;
    if (FAILED(device->CreateRasterizerState(&rasterizer_desc, &rasterizer_)))
        return false;

    D3D11_DEPTH_STENCIL_DESC depth_desc = {};
    depth_desc.DepthEnable = FALSE;
    depth_desc.StencilEnable = FALSE;
    if (FAILED(device->CreateDepthStencilState(&depth_desc, &depth_stencil_)))
        return false;

    D3D11_BLEND_DESC opaque_alpha_desc = {};
    auto &alpha_target = opaque_alpha_desc.RenderTarget[0];
    alpha_target.SrcBlend = alpha_target.SrcBlendAlpha = D3D11_BLEND_ONE;
    alpha_target.DestBlend = alpha_target.DestBlendAlpha = D3D11_BLEND_ZERO;
    alpha_target.BlendOp = alpha_target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    alpha_target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALPHA;
    if (FAILED(device->CreateBlendState(&opaque_alpha_desc, &opaque_alpha_blend_)))
        return false;

    if (FAILED(device->CreateDeferredContext(0, &deferred_context_)))
        return false;

    return true;
}

void d3d11_pair_renderer::reset() noexcept
{
    deferred_context_.Reset();
    depth_stencil_.Reset();
    opaque_alpha_blend_.Reset();
    rasterizer_.Reset();
    sampler_.Reset();
    constants_.Reset();
    pixel_shader_.Reset();
    vertex_shader_.Reset();
    context_vtable_check_count_.store(0, std::memory_order_relaxed);
    context_vtable_preserved_.store(true, std::memory_order_relaxed);
}

bool d3d11_pair_renderer::render(
    ID3D11DeviceContext *context,
    ID3D11RenderTargetView *target,
    ID3D11ShaderResourceView *a,
    ID3D11ShaderResourceView *b,
    std::uint32_t target_width,
    std::uint32_t target_height,
    const pair_render_settings &settings) const
{
    failure_operation_ = "none";
    failure_result_ = S_OK;
    if (context == nullptr || target == nullptr ||
        (settings.layout != pair_layout::divider_overlay && settings.layout != pair_layout::opaque_alpha &&
            (a == nullptr || b == nullptr)) ||
        target_width == 0 || target_height == 0 || deferred_context_ == nullptr)
        return fail("render prerequisites", E_INVALIDARG);

    void **const context_vtable = *reinterpret_cast<void ***>(context);
    if (context_vtable == nullptr)
        return fail("immediate context vtable", E_POINTER);
    std::array<void *, observed_context_vtable_slots.size()> context_entries_before = {};
    for (std::size_t index = 0; index < observed_context_vtable_slots.size(); ++index)
        context_entries_before[index] = context_vtable[observed_context_vtable_slots[index]];

    D3D11_MAPPED_SUBRESOURCE mapped = {};
    HRESULT result = deferred_context_->Map(constants_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(result))
        return fail("Map(constants)", result);

    layout_animation_frame animation;
    if(settings.animation_override)animation=*settings.animation_override;
    else if(settings.animation_channel)animation=layout_animations_[settings.animation_channel-1].sample(settings.layout,
        settings.split_position,settings.crop_position,static_cast<float>(target_width)/target_height,settings.crop_scale_x,settings.crop_scale_y);
    const renderer_constants values = {
        static_cast<std::uint32_t>(settings.layout),
        animation.active && animation.overlap==layout_overlap::wipe?animation.divider:settings.split_position,
        settings.divider_width_pixels / static_cast<float>(target_width),
        settings.show_divider && !animation.active ? 1U : 0U,
        settings.crop_scale_x,
        settings.crop_scale_y,
        static_cast<float>(target_width) / static_cast<float>(target_height),
        std::clamp(settings.crop_position, 0.0F, 1.0F),
        animation.active?1u:0u,static_cast<std::uint32_t>(animation.overlap),{},animation.current,
        settings.divider_color,
    };
    std::memcpy(mapped.pData, &values, sizeof(values));
    deferred_context_->Unmap(constants_.Get(), 0);

    const D3D11_VIEWPORT viewport = {
        0.0F,
        0.0F,
        static_cast<float>(target_width),
        static_cast<float>(target_height),
        0.0F,
        1.0F,
    };
    deferred_context_->RSSetViewports(1, &viewport);
    deferred_context_->RSSetState(rasterizer_.Get());
    deferred_context_->IASetInputLayout(nullptr);
    deferred_context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    deferred_context_->VSSetShader(vertex_shader_.Get(), nullptr, 0);
    deferred_context_->PSSetShader(pixel_shader_.Get(), nullptr, 0);

    ID3D11Buffer *constant_buffers[] = { constants_.Get() };
    ID3D11SamplerState *samplers[] = { sampler_.Get() };
    ID3D11ShaderResourceView *resources[] = { a, b };
    deferred_context_->PSSetConstantBuffers(0, 1, constant_buffers);
    deferred_context_->PSSetSamplers(0, 1, samplers);
    deferred_context_->PSSetShaderResources(0, 2, resources);
    deferred_context_->OMSetDepthStencilState(depth_stencil_.Get(), 0);
    deferred_context_->OMSetBlendState(settings.layout == pair_layout::opaque_alpha ?
        opaque_alpha_blend_.Get() : nullptr, nullptr, 0xFFFFFFFFU);
    deferred_context_->OMSetRenderTargets(1, &target, nullptr);
    deferred_context_->Draw(3, 0);

    ID3D11ShaderResourceView *null_resources[] = { nullptr, nullptr };
    deferred_context_->PSSetShaderResources(0, 2, null_resources);

    Microsoft::WRL::ComPtr<ID3D11CommandList> command_list;
    result = deferred_context_->FinishCommandList(FALSE, &command_list);
    if (FAILED(result) || command_list == nullptr)
        return fail("FinishCommandList", FAILED(result) ? result : E_FAIL);

    context->ExecuteCommandList(command_list.Get(), TRUE);
    void **const context_vtable_after = *reinterpret_cast<void ***>(context);
    bool vtable_preserved = context_vtable_after == context_vtable;
    for (std::size_t index = 0;
         vtable_preserved && index < observed_context_vtable_slots.size();
         ++index)
    {
        vtable_preserved =
            context_vtable_after[observed_context_vtable_slots[index]] == context_entries_before[index];
    }
    context_vtable_check_count_.fetch_add(1, std::memory_order_relaxed);
    if (!vtable_preserved)
        context_vtable_preserved_.store(false, std::memory_order_relaxed);
    // Runtime/hook dispatch changes are observations, not GPU command failures.
    // Never restore a borrowed context's dispatch table or latch rendering off.
    return true;
}

std::uint64_t d3d11_pair_renderer::context_vtable_check_count() const noexcept
{
    return context_vtable_check_count_.load(std::memory_order_relaxed);
}

bool d3d11_pair_renderer::context_vtable_preserved() const noexcept
{
    return context_vtable_preserved_.load(std::memory_order_relaxed);
}
} // namespace twinmeleon
