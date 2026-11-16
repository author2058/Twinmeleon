#include "d3d11_temporal_alignment.hpp"
#include "temporal_alignment_shader.hpp"

#include <d3dcompiler.h>

#include <cstring>

namespace twinmeleon
{
namespace
{
using Microsoft::WRL::ComPtr;

HRESULT create_shader(ID3D11Device *device, const char *entry, ComPtr<ID3D11ComputeShader> &shader)
{
    ComPtr<ID3DBlob> code, errors;
    const HRESULT compiled = D3DCompile(temporal_alignment_shader_source,
        std::strlen(temporal_alignment_shader_source), "Twinmeleon shared temporal alignment",
        nullptr, nullptr, entry, "cs_5_0", D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3,
        0, &code, &errors);
    if (FAILED(compiled))
    {
        if (errors != nullptr) OutputDebugStringA(static_cast<const char *>(errors->GetBufferPointer()));
        return compiled;
    }
    return device->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &shader);
}

HRESULT create_scores(ID3D11Device *device, UINT count, ComPtr<ID3D11Buffer> &buffer,
    ComPtr<ID3D11UnorderedAccessView> &view)
{
    D3D11_BUFFER_DESC desc = {};
    desc.ByteWidth = count * sizeof(UINT);
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    desc.StructureByteStride = sizeof(UINT);
    const HRESULT created = device->CreateBuffer(&desc, nullptr, &buffer);
    if (FAILED(created)) return created;
    D3D11_UNORDERED_ACCESS_VIEW_DESC uav = {};
    uav.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    uav.Buffer.NumElements = count;
    return device->CreateUnorderedAccessView(buffer.Get(), &uav, &view);
}

bool view_extent(ID3D11ShaderResourceView *view, UINT &width, UINT &height)
{
    if (view == nullptr) return false;
    ComPtr<ID3D11Resource> resource;
    ComPtr<ID3D11Texture2D> texture;
    view->GetResource(&resource);
    if (resource == nullptr || FAILED(resource.As(&texture))) return false;
    D3D11_TEXTURE2D_DESC desc = {};
    texture->GetDesc(&desc);
    D3D11_SHADER_RESOURCE_VIEW_DESC srv = {};
    view->GetDesc(&srv);
    if (srv.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D || desc.SampleDesc.Count != 1) return false;
    width = desc.Width >> srv.Texture2D.MostDetailedMip;
    height = desc.Height >> srv.Texture2D.MostDetailedMip;
    return width != 0 && height != 0;
}
} // namespace

bool d3d11_temporal_alignment::initialize(ID3D11Device *device) noexcept
{
    if (device_.Get() == device && commands_ != nullptr) return true;
    device_ = device;
    commands_.Reset();
    output_view_.Reset(); output_uav_.Reset(); output_.Reset();
    width_ = height_ = 0;
    if (FAILED(last_error_ = create_shader(device, "reset_alignment", reset_)) ||
        FAILED(last_error_ = create_shader(device, "score_alignment", score_)) ||
        FAILED(last_error_ = create_shader(device, "select_alignment", select_)) ||
        FAILED(last_error_ = create_shader(device, "compose_main", compose_)) ||
        FAILED(last_error_ = create_scores(device, alignment_candidate_count, scores_, scores_uav_)) ||
        FAILED(last_error_ = create_scores(device, alignment_result_count, result_, result_uav_))) return false;
    D3D11_BUFFER_DESC desc = {};
    desc.ByteWidth = sizeof(temporal_alignment_constants);
    desc.Usage = D3D11_USAGE_DYNAMIC;
    desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(last_error_ = device->CreateBuffer(&desc, nullptr, &constants_))) return false;
    D3D11_SAMPLER_DESC sampler = {};
    sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(last_error_ = device->CreateSamplerState(&sampler, &sampler_))) return false;
    return SUCCEEDED(last_error_ = device->CreateDeferredContext(0, &commands_));
}

bool d3d11_temporal_alignment::ensure_output(UINT width, UINT height) noexcept
{
    if (output_view_ != nullptr && width_ == width && height_ == height) return true;
    output_view_.Reset(); output_uav_.Reset(); output_.Reset();
    D3D11_TEXTURE2D_DESC desc = {};
    desc.Width = width; desc.Height = height;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    // Float normalization preserves HDR/linear samples and avoids pretending
    // sRGB/BGRA storage is a typed UAV. The later RTV consumer owns encoding.
    desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    if (FAILED(last_error_ = device_->CreateTexture2D(&desc, nullptr, &output_)) ||
        FAILED(last_error_ = device_->CreateUnorderedAccessView(output_.Get(), nullptr, &output_uav_)) ||
        FAILED(last_error_ = device_->CreateShaderResourceView(output_.Get(), nullptr, &output_view_))) return false;
    width_ = width; height_ = height;
    return true;
}

bool d3d11_temporal_alignment::normalize(ID3D11DeviceContext *context,
    ID3D11ShaderResourceView *a, ID3D11ShaderResourceView *b,
    temporal_jitter_compensation_mode mode, ComPtr<ID3D11ShaderResourceView> &aligned_a,
    ID3D11Buffer *supplied_result, bool use_constant_source) noexcept
{
    UINT a_width = 0, a_height = 0, width = 0, height = 0;
    if (context == nullptr || !view_extent(a, a_width, a_height) || !view_extent(b, width, height))
    {
        last_error_ = E_INVALIDARG;
        return false;
    }
    ComPtr<ID3D11Device> device;
    context->GetDevice(&device);
    if (!initialize(device.Get()) || !ensure_output(width, height)) return false;
    auto flags = temporal_jitter_axis_flip_for(mode);
    if (use_constant_source && supplied_result == nullptr) flags.enabled = false;
    const temporal_alignment_constants values = {1, 0.5F, 0, width, height, a_width, a_height,
        flags.automatic ? 1U : 0U, flags.enabled ? 1U : 0U, flags.x ? 1U : 0U, flags.y ? 1U : 0U,
        alignment_minimum_improvement};
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    if (FAILED(last_error_ = commands_->Map(constants_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
    std::memcpy(mapped.pData, &values, sizeof(values));
    commands_->Unmap(constants_.Get(), 0);
    ID3D11Buffer *buffers[] = {constants_.Get()};
    ID3D11ShaderResourceView *sources[] = {a, b};
    ID3D11SamplerState *samplers[] = {sampler_.Get()};
    ID3D11UnorderedAccessView *uavs[] = {output_uav_.Get(), scores_uav_.Get(), result_uav_.Get()};
    commands_->CSSetConstantBuffers(0, 1, buffers);
    commands_->CSSetShaderResources(0, 2, sources);
    commands_->CSSetSamplers(0, 1, samplers);
    commands_->CSSetUnorderedAccessViews(0, 3, uavs, nullptr);
    // DX11 orders UAV accesses between dispatches. DX12 explicitly inserts
    // barriers at these same steps; those synchronization calls cannot be shared.
    if (flags.enabled && !use_constant_source)
    {
        commands_->CSSetShader(reset_.Get(), nullptr, 0);
        commands_->Dispatch((alignment_candidate_count + 63U) / 64U, 1, 1);
        commands_->CSSetShader(score_.Get(), nullptr, 0);
        commands_->Dispatch((alignment_sample_width + 7U) / 8U,
            (alignment_sample_height + 7U) / 8U, alignment_candidate_count);
        commands_->CSSetShader(select_.Get(), nullptr, 0);
        commands_->Dispatch(1, 1, 1);
    }
    else if (flags.enabled)
        commands_->CopyResource(result_.Get(), supplied_result);
    commands_->CSSetShader(compose_.Get(), nullptr, 0);
    commands_->Dispatch((width + 7U) / 8U, (height + 7U) / 8U, 1);
    ID3D11ShaderResourceView *null_sources[] = {nullptr, nullptr};
    ID3D11UnorderedAccessView *null_uavs[] = {nullptr, nullptr, nullptr};
    commands_->CSSetShaderResources(0, 2, null_sources);
    commands_->CSSetUnorderedAccessViews(0, 3, null_uavs, nullptr);
    ComPtr<ID3D11CommandList> list;
    if (FAILED(last_error_ = commands_->FinishCommandList(FALSE, &list))) return false;
    // Restore the game's immediate-context state exactly like the pair renderer.
    context->ExecuteCommandList(list.Get(), TRUE);
    aligned_a = output_view_;
    return true;
}
} // namespace twinmeleon
