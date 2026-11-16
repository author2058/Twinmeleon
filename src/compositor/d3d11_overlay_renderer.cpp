#include "d3d11_overlay_renderer.hpp"

#include <d3dcompiler.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

namespace
{
constexpr char vertex_shader_source[] = R"hlsl(
cbuffer Transform : register(b0)
{
    float2 coordinate_scale;
    float2 coordinate_offset;
    float2 target_size;
    float2 padding;
};

struct VSInput
{
    float2 position : POSITION;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
};

struct VSOutput
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
};

VSOutput main(VSInput input)
{
    const float2 pixel = input.position * coordinate_scale + coordinate_offset;
    VSOutput output;
    output.position = float4(
        pixel.x * 2.0 / target_size.x - 1.0,
        1.0 - pixel.y * 2.0 / target_size.y,
        0.0,
        1.0);
    output.uv = input.uv;
    output.color = input.color;
    return output;
}
)hlsl";

constexpr char pixel_shader_source[] = R"hlsl(
Texture2D<float4> overlay_texture : register(t0);
SamplerState linear_sampler : register(s0);

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0, float4 color : COLOR0) : SV_Target
{
    return color * overlay_texture.Sample(linear_sampler, uv);
}
)hlsl";

bool compile_shader(const char *source, const char *target, Microsoft::WRL::ComPtr<ID3DBlob> &bytecode)
{
    Microsoft::WRL::ComPtr<ID3DBlob> errors;
    const HRESULT result = D3DCompile(
        source,
        std::strlen(source),
        "Twinmeleon embedded overlay renderer",
        nullptr,
        nullptr,
        "main",
        target,
        D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3,
        0,
        &bytecode,
        &errors);
    if (FAILED(result) && errors != nullptr)
        OutputDebugStringA(static_cast<const char *>(errors->GetBufferPointer()));
    return SUCCEEDED(result);
}

struct alignas(16) renderer_constants
{
    float coordinate_scale[2];
    float coordinate_offset[2];
    float target_size[2];
    float padding[2];
};

std::size_t grown_capacity(std::size_t required, std::size_t reserve)
{
    return required > std::numeric_limits<std::size_t>::max() - reserve ? required : required + reserve;
}
} // namespace

namespace twinmeleon
{
bool d3d11_overlay_renderer::initialize(ID3D11Device *device)
{
    reset();
    if (device == nullptr)
        return false;
    device_ = device;

    Microsoft::WRL::ComPtr<ID3DBlob> vertex_bytecode;
    Microsoft::WRL::ComPtr<ID3DBlob> pixel_bytecode;
    if (!compile_shader(vertex_shader_source, "vs_5_0", vertex_bytecode) ||
        !compile_shader(pixel_shader_source, "ps_5_0", pixel_bytecode))
        return false;

    if (FAILED(device_->CreateVertexShader(
            vertex_bytecode->GetBufferPointer(),
            vertex_bytecode->GetBufferSize(),
            nullptr,
            &vertex_shader_)) ||
        FAILED(device_->CreatePixelShader(
            pixel_bytecode->GetBufferPointer(),
            pixel_bytecode->GetBufferSize(),
            nullptr,
            &pixel_shader_)))
        return false;

    const D3D11_INPUT_ELEMENT_DESC input_elements[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, static_cast<UINT>(offsetof(ImDrawVert, pos)), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, static_cast<UINT>(offsetof(ImDrawVert, uv)), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, static_cast<UINT>(offsetof(ImDrawVert, col)), D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    if (FAILED(device_->CreateInputLayout(
            input_elements,
            static_cast<UINT>(std::size(input_elements)),
            vertex_bytecode->GetBufferPointer(),
            vertex_bytecode->GetBufferSize(),
            &input_layout_)))
        return false;

    D3D11_BUFFER_DESC constant_desc = {};
    constant_desc.ByteWidth = sizeof(renderer_constants);
    constant_desc.Usage = D3D11_USAGE_DYNAMIC;
    constant_desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    constant_desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device_->CreateBuffer(&constant_desc, nullptr, &constants_)))
        return false;

    D3D11_SAMPLER_DESC sampler_desc = {};
    sampler_desc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler_desc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_desc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_desc.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(device_->CreateSamplerState(&sampler_desc, &sampler_)))
        return false;

    D3D11_BLEND_DESC blend_desc = {};
    D3D11_RENDER_TARGET_BLEND_DESC &target_blend = blend_desc.RenderTarget[0];
    target_blend.BlendEnable = TRUE;
    target_blend.SrcBlend = D3D11_BLEND_SRC_ALPHA;
    target_blend.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    target_blend.BlendOp = D3D11_BLEND_OP_ADD;
    target_blend.SrcBlendAlpha = D3D11_BLEND_ONE;
    target_blend.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    target_blend.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    target_blend.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(device_->CreateBlendState(&blend_desc, &blend_)))
        return false;

    D3D11_RASTERIZER_DESC rasterizer_desc = {};
    rasterizer_desc.FillMode = D3D11_FILL_SOLID;
    rasterizer_desc.CullMode = D3D11_CULL_NONE;
    rasterizer_desc.ScissorEnable = TRUE;
    rasterizer_desc.DepthClipEnable = TRUE;
    if (FAILED(device_->CreateRasterizerState(&rasterizer_desc, &rasterizer_)))
        return false;

    D3D11_DEPTH_STENCIL_DESC depth_desc = {};
    depth_desc.DepthEnable = FALSE;
    depth_desc.StencilEnable = FALSE;
    if (FAILED(device_->CreateDepthStencilState(&depth_desc, &depth_stencil_)))
        return false;

    Microsoft::WRL::ComPtr<ID3D11Device1> device1;
    if (FAILED(device_->QueryInterface(IID_PPV_ARGS(&device1))))
        return false;
    const std::array feature_levels = { device_->GetFeatureLevel() };
    D3D_FEATURE_LEVEL selected_level = D3D_FEATURE_LEVEL_11_0;
    if (FAILED(device1->CreateDeviceContextState(
            0,
            feature_levels.data(),
            static_cast<UINT>(feature_levels.size()),
            D3D11_SDK_VERSION,
            __uuidof(ID3D11Device),
            &selected_level,
            &isolated_state_)))
        return false;

    return true;
}

void d3d11_overlay_renderer::reset() noexcept
{
    last_skipped_callback_count_ = 0;
    index_capacity_ = 0;
    vertex_capacity_ = 0;
    meshes_.clear();
    isolated_state_.Reset();
    depth_stencil_.Reset();
    rasterizer_.Reset();
    blend_.Reset();
    sampler_.Reset();
    indices_.Reset();
    vertices_.Reset();
    constants_.Reset();
    input_layout_.Reset();
    pixel_shader_.Reset();
    vertex_shader_.Reset();
    device_.Reset();
}

bool d3d11_overlay_renderer::ensure_buffers(std::size_t vertex_count, std::size_t index_count)
{
    if (device_ == nullptr || vertex_count == 0 || index_count == 0)
        return false;

    if (vertex_count > vertex_capacity_)
    {
        const std::size_t capacity = grown_capacity(vertex_count, 5000);
        if (capacity > std::numeric_limits<UINT>::max() / sizeof(ImDrawVert))
            return false;
        D3D11_BUFFER_DESC desc = {};
        desc.ByteWidth = static_cast<UINT>(capacity * sizeof(ImDrawVert));
        desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        Microsoft::WRL::ComPtr<ID3D11Buffer> buffer;
        if (FAILED(device_->CreateBuffer(&desc, nullptr, &buffer)))
            return false;
        vertices_ = std::move(buffer);
        vertex_capacity_ = capacity;
    }

    if (index_count > index_capacity_)
    {
        const std::size_t capacity = grown_capacity(index_count, 10000);
        if (capacity > std::numeric_limits<UINT>::max() / sizeof(ImDrawIdx))
            return false;
        D3D11_BUFFER_DESC desc = {};
        desc.ByteWidth = static_cast<UINT>(capacity * sizeof(ImDrawIdx));
        desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.BindFlags = D3D11_BIND_INDEX_BUFFER;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        Microsoft::WRL::ComPtr<ID3D11Buffer> buffer;
        if (FAILED(device_->CreateBuffer(&desc, nullptr, &buffer)))
            return false;
        indices_ = std::move(buffer);
        index_capacity_ = capacity;
    }

    return true;
}

bool d3d11_overlay_renderer::render(
    ID3D11DeviceContext *context,
    ID3D11RenderTargetView *target,
    std::uint32_t target_width,
    std::uint32_t target_height,
    const ImDrawData &draw_data,
    const std::function<ID3D11ShaderResourceView *(ImTextureID)> &resolve_texture)
{
    meshes_.clear();
    meshes_.reserve(draw_data.CmdListsCount);
    for(const auto* list:draw_data.CmdLists)
        meshes_.push_back({{list->VtxBuffer.Data,static_cast<std::size_t>(list->VtxBuffer.Size)},
            {list->IdxBuffer.Data,static_cast<std::size_t>(list->IdxBuffer.Size)},
            {list->CmdBuffer.Data,static_cast<std::size_t>(list->CmdBuffer.Size)}});
    return render_meshes(context,target,target_width,target_height,meshes_,draw_data.DisplaySize,
        draw_data.DisplayPos,draw_data.FramebufferScale,resolve_texture);
}

bool d3d11_overlay_renderer::render_meshes(ID3D11DeviceContext *context,ID3D11RenderTargetView *target,
    std::uint32_t target_width,std::uint32_t target_height,std::span<const overlay_mesh> meshes,
    ImVec2 display_size,ImVec2 display_position,ImVec2 framebuffer_scale,
    const std::function<ID3D11ShaderResourceView *(ImTextureID)> &resolve_texture)
{
    last_skipped_callback_count_ = 0;
    std::size_t vertex_count=0,index_count=0;
    for(const auto& mesh:meshes){vertex_count+=mesh.vertices.size();index_count+=mesh.indices.size();}
    if(vertex_count==0 || index_count==0)
        return true;
    if (context == nullptr || target == nullptr || target_width == 0 || target_height == 0 ||
        isolated_state_ == nullptr || display_size.x <= 0.0F || display_size.y <= 0.0F ||
        !ensure_buffers(vertex_count,index_count))
        return false;

    D3D11_MAPPED_SUBRESOURCE mapped_vertices = {};
    if (FAILED(context->Map(vertices_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped_vertices)))
        return false;
    auto *vertex_destination = static_cast<ImDrawVert *>(mapped_vertices.pData);
    for (const auto& mesh:meshes)
    {
        std::memcpy(vertex_destination,mesh.vertices.data(),mesh.vertices.size_bytes());
        vertex_destination+=mesh.vertices.size();
    }
    context->Unmap(vertices_.Get(), 0);

    D3D11_MAPPED_SUBRESOURCE mapped_indices = {};
    if (FAILED(context->Map(indices_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped_indices)))
        return false;
    auto *index_destination = static_cast<ImDrawIdx *>(mapped_indices.pData);
    for (const auto& mesh:meshes)
    {
        std::memcpy(index_destination,mesh.indices.data(),mesh.indices.size_bytes());
        index_destination+=mesh.indices.size();
    }
    context->Unmap(indices_.Get(), 0);

    const float framebuffer_scale_x = framebuffer_scale.x > 0.0F ? framebuffer_scale.x : 1.0F;
    const float framebuffer_scale_y = framebuffer_scale.y > 0.0F ? framebuffer_scale.y : 1.0F;
    const float source_width = display_size.x * framebuffer_scale_x;
    const float source_height = display_size.y * framebuffer_scale_y;
    const float fit_scale = std::min(
        static_cast<float>(target_width) / source_width,
        static_cast<float>(target_height) / source_height);
    const float coordinate_scale_x = framebuffer_scale_x * fit_scale;
    const float coordinate_scale_y = framebuffer_scale_y * fit_scale;
    const float destination_x = (static_cast<float>(target_width) - source_width * fit_scale) * 0.5F;
    const float destination_y = (static_cast<float>(target_height) - source_height * fit_scale) * 0.5F;

    D3D11_MAPPED_SUBRESOURCE mapped_constants = {};
    if (FAILED(context->Map(constants_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped_constants)))
        return false;
    const renderer_constants constants = {
        { coordinate_scale_x, coordinate_scale_y },
        {
            destination_x - display_position.x * coordinate_scale_x,
            destination_y - display_position.y * coordinate_scale_y,
        },
        { static_cast<float>(target_width), static_cast<float>(target_height) },
        {},
    };
    std::memcpy(mapped_constants.pData, &constants, sizeof(constants));
    context->Unmap(constants_.Get(), 0);

    Microsoft::WRL::ComPtr<ID3D11DeviceContext1> context1;
    if (FAILED(context->QueryInterface(IID_PPV_ARGS(&context1))))
        return false;
    Microsoft::WRL::ComPtr<ID3DDeviceContextState> previous_state;
    context1->SwapDeviceContextState(isolated_state_.Get(), &previous_state);

    const auto setup_render_state = [&]() {
        const D3D11_VIEWPORT viewport = {
            0.0F,
            0.0F,
            static_cast<float>(target_width),
            static_cast<float>(target_height),
            0.0F,
            1.0F,
        };
        context->RSSetViewports(1, &viewport);
        context->RSSetState(rasterizer_.Get());
        context->IASetInputLayout(input_layout_.Get());
        const UINT stride = sizeof(ImDrawVert);
        const UINT offset = 0;
        ID3D11Buffer *vertex_buffer = vertices_.Get();
        context->IASetVertexBuffers(0, 1, &vertex_buffer, &stride, &offset);
        context->IASetIndexBuffer(indices_.Get(), sizeof(ImDrawIdx) == 2 ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT, 0);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(vertex_shader_.Get(), nullptr, 0);
        ID3D11Buffer *constant_buffer = constants_.Get();
        context->VSSetConstantBuffers(0, 1, &constant_buffer);
        context->PSSetShader(pixel_shader_.Get(), nullptr, 0);
        ID3D11SamplerState *sampler = sampler_.Get();
        context->PSSetSamplers(0, 1, &sampler);
        const float blend_factor[4] = {};
        context->OMSetBlendState(blend_.Get(), blend_factor, 0xFFFFFFFFU);
        context->OMSetDepthStencilState(depth_stencil_.Get(), 0);
        context->OMSetRenderTargets(1, &target, nullptr);
    };
    setup_render_state();

    int global_vertex_offset = 0;
    int global_index_offset = 0;
    for (const auto& mesh:meshes)
    {
        for (const ImDrawCmd &command : mesh.commands)
        {
            if (command.UserCallback != nullptr)
            {
                if (command.UserCallback == ImDrawCallback_ResetRenderState)
                    setup_render_state();
                else
                    ++last_skipped_callback_count_;
                continue;
            }

            const float clip_left = (command.ClipRect.x - display_position.x) * coordinate_scale_x + destination_x;
            const float clip_top = (command.ClipRect.y - display_position.y) * coordinate_scale_y + destination_y;
            const float clip_right = (command.ClipRect.z - display_position.x) * coordinate_scale_x + destination_x;
            const float clip_bottom = (command.ClipRect.w - display_position.y) * coordinate_scale_y + destination_y;
            const D3D11_RECT scissor = {
                static_cast<LONG>(std::max(0.0F, std::floor(clip_left))),
                static_cast<LONG>(std::max(0.0F, std::floor(clip_top))),
                static_cast<LONG>(std::min(static_cast<float>(target_width), std::ceil(clip_right))),
                static_cast<LONG>(std::min(static_cast<float>(target_height), std::ceil(clip_bottom))),
            };
            if (scissor.right <= scissor.left || scissor.bottom <= scissor.top)
                continue;
            context->RSSetScissorRects(1, &scissor);

            // ReShade's D3D12 ImTextureID is a descriptor handle, not a D3D11
            // COM pointer. The caller must resolve it on the D3D11On12 device.
            auto *texture = resolve_texture ? resolve_texture(command.GetTexID()) :
                reinterpret_cast<ID3D11ShaderResourceView *>(
                    static_cast<std::uintptr_t>(command.GetTexID()));
            if (texture == nullptr)
                continue;
            context->PSSetShaderResources(0, 1, &texture);
            context->DrawIndexed(
                command.ElemCount,
                command.IdxOffset + global_index_offset,
                static_cast<INT>(command.VtxOffset) + global_vertex_offset);
        }
        global_index_offset += static_cast<int>(mesh.indices.size());
        global_vertex_offset += static_cast<int>(mesh.vertices.size());
    }

    ID3D11ShaderResourceView *null_texture = nullptr;
    context->PSSetShaderResources(0, 1, &null_texture);
    context1->SwapDeviceContextState(previous_state.Get(), nullptr);
    return true;
}

std::uint32_t d3d11_overlay_renderer::last_skipped_callback_count() const noexcept
{
    return last_skipped_callback_count_;
}
} // namespace twinmeleon
