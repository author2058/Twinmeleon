#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <d3d11_1.h>
#include <imgui.h>
#include <wrl/client.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace twinmeleon
{
struct overlay_mesh
{
    std::span<const ImDrawVert> vertices;
    std::span<const ImDrawIdx> indices;
    std::span<const ImDrawCmd> commands;
};
class d3d11_overlay_renderer
{
public:
    bool initialize(ID3D11Device *device);
    void reset() noexcept;

    bool render(
        ID3D11DeviceContext *context,
        ID3D11RenderTargetView *target,
        std::uint32_t target_width,
        std::uint32_t target_height,
        const ImDrawData &draw_data,
        const std::function<ID3D11ShaderResourceView *(ImTextureID)> &resolve_texture = {});

    bool render_meshes(ID3D11DeviceContext *context, ID3D11RenderTargetView *target,
        std::uint32_t target_width, std::uint32_t target_height,
        std::span<const overlay_mesh> meshes, ImVec2 display_size,
        ImVec2 display_position = {}, ImVec2 framebuffer_scale = {1, 1},
        const std::function<ID3D11ShaderResourceView *(ImTextureID)> &resolve_texture = {});

    std::uint32_t last_skipped_callback_count() const noexcept;

private:
    bool ensure_buffers(std::size_t vertex_count, std::size_t index_count);

    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vertex_shader_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> pixel_shader_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> input_layout_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> vertices_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> indices_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> blend_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rasterizer_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depth_stencil_;
    Microsoft::WRL::ComPtr<ID3DDeviceContextState> isolated_state_;
    std::size_t vertex_capacity_ = 0;
    std::size_t index_capacity_ = 0;
    std::uint32_t last_skipped_callback_count_ = 0;
    std::vector<overlay_mesh> meshes_;
};
} // namespace twinmeleon
