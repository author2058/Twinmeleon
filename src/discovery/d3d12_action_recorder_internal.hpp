#pragma once

#include "d3d12_action_recorder.hpp"
#include "d3d12_capture_safety.hpp"
#include "fnv1a.hpp"

#include <Windows.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <span>

namespace twinmeleon
{
using Microsoft::WRL::ComPtr;
extern thread_local ID3D12GraphicsCommandList *sweep_recording_list_on_thread;

// Compile-time switches used only to isolate GPU stages during fault localization.
constexpr bool diagnostic_bypass_runtime_compositor = false;
constexpr bool diagnostic_bypass_runtime_copies = false;
constexpr bool diagnostic_bypass_copy_source_barriers = false;
constexpr bool diagnostic_use_copy_texture_region = false;

constexpr bool runtime_observation_has(
    d3d12_runtime_observation value,
    d3d12_runtime_observation flag) noexcept
{
    return (static_cast<std::uint8_t>(value) & static_cast<std::uint8_t>(flag)) != 0;
}

inline void mix_hash(std::uint64_t &hash, const void *data, std::size_t size) noexcept
{
    constexpr std::uint64_t prime = 1099511628211ULL;
    hash ^= fnv1a(data, size);
    hash *= prime;
}

template <typename Value>
inline void mix_value(std::uint64_t &hash, const Value &value) noexcept
{
    mix_hash(hash, &value, sizeof(value));
}

inline std::uint64_t resource_description_hash(ID3D12Resource *resource) noexcept
{
    if (resource == nullptr)
        return 0;
    const D3D12_RESOURCE_DESC desc = resource->GetDesc();
    const std::uint64_t fields[] = {
        static_cast<std::uint64_t>(desc.Dimension),
        desc.Alignment,
        desc.Width,
        desc.Height,
        desc.DepthOrArraySize,
        desc.MipLevels,
        static_cast<std::uint64_t>(desc.Format),
        desc.SampleDesc.Count,
        desc.SampleDesc.Quality,
        static_cast<std::uint64_t>(desc.Layout),
        static_cast<std::uint64_t>(desc.Flags),
    };
    return fnv1a(fields, sizeof(fields));
}

inline std::uint64_t shader_bytecode_hash(const D3D12_SHADER_BYTECODE &bytecode) noexcept
{
    return bytecode.pShaderBytecode != nullptr && bytecode.BytecodeLength > 0
        ? fnv1a(bytecode.pShaderBytecode, bytecode.BytecodeLength)
        : 0;
}

inline std::uint64_t compute_pipeline_structure_hash(
    const D3D12_COMPUTE_PIPELINE_STATE_DESC &description) noexcept
{
    const std::uint64_t fields[] = {
        description.NodeMask,
        static_cast<std::uint64_t>(description.Flags),
        description.CS.BytecodeLength,
        description.CachedPSO.CachedBlobSizeInBytes,
    };
    return fnv1a(fields, sizeof(fields));
}

inline std::uint64_t graphics_shader_hash(
    const D3D12_GRAPHICS_PIPELINE_STATE_DESC &description) noexcept
{
    std::uint64_t hash = 14695981039346656037ULL;
    const D3D12_SHADER_BYTECODE stages[] = {
        description.VS, description.PS, description.DS, description.HS, description.GS,
    };
    for (const D3D12_SHADER_BYTECODE &stage : stages)
    {
        const std::uint64_t stage_fields[] = {
            shader_bytecode_hash(stage), stage.BytecodeLength,
        };
        mix_hash(hash, stage_fields, sizeof(stage_fields));
    }
    return hash;
}

inline std::uint64_t graphics_pipeline_structure_hash(
    const D3D12_GRAPHICS_PIPELINE_STATE_DESC &description) noexcept
{
    std::uint64_t hash = 14695981039346656037ULL;
    mix_hash(hash, &description.BlendState, sizeof(description.BlendState));
    mix_hash(hash, &description.RasterizerState, sizeof(description.RasterizerState));
    mix_hash(hash, &description.DepthStencilState, sizeof(description.DepthStencilState));
    const std::uint64_t fields[] = {
        description.SampleMask,
        static_cast<std::uint64_t>(description.IBStripCutValue),
        static_cast<std::uint64_t>(description.PrimitiveTopologyType),
        description.NumRenderTargets,
        static_cast<std::uint64_t>(description.DSVFormat),
        description.SampleDesc.Count,
        description.SampleDesc.Quality,
        description.NodeMask,
        static_cast<std::uint64_t>(description.Flags),
        description.InputLayout.NumElements,
        description.StreamOutput.NumEntries,
        description.StreamOutput.NumStrides,
        description.CachedPSO.CachedBlobSizeInBytes,
    };
    mix_hash(hash, fields, sizeof(fields));
    mix_hash(hash, description.RTVFormats, sizeof(description.RTVFormats));
    return hash;
}

inline std::uint64_t shader_resource_view_hash(
    ID3D12Resource *resource,
    const D3D12_SHADER_RESOURCE_VIEW_DESC *description) noexcept
{
    std::uint64_t hash = resource_description_hash(resource);
    if (description == nullptr)
        return hash;
    const std::uint64_t fields[] = {
        static_cast<std::uint64_t>(description->Format),
        static_cast<std::uint64_t>(description->ViewDimension),
        description->Shader4ComponentMapping,
        fnv1a(description, sizeof(*description)),
    };
    mix_hash(hash, fields, sizeof(fields));
    return hash;
}

inline std::uint64_t unordered_access_view_hash(
    ID3D12Resource *resource,
    ID3D12Resource *counter_resource,
    const D3D12_UNORDERED_ACCESS_VIEW_DESC *description) noexcept
{
    std::uint64_t hash = resource_description_hash(resource);
    const std::uint64_t counter_hash = resource_description_hash(counter_resource);
    mix_value(hash, counter_hash);
    if (description == nullptr)
        return hash;
    const std::uint64_t fields[] = {
        static_cast<std::uint64_t>(description->Format),
        static_cast<std::uint64_t>(description->ViewDimension),
        fnv1a(description, sizeof(*description)),
    };
    mix_hash(hash, fields, sizeof(fields));
    return hash;
}

template <typename ViewDescription>
inline std::uint64_t render_target_view_hash(
    ID3D12Resource *resource,
    const ViewDescription *description) noexcept
{
    std::uint64_t hash = resource_description_hash(resource);
    if (description != nullptr)
        mix_hash(hash, description, sizeof(*description));
    return hash;
}

inline std::uint64_t descriptor_content_signature(UINT kind, ID3D12Resource* resource,
    ID3D12Resource* counter, const void* description) noexcept
{
    std::uint64_t fields[]{kind,0};
    switch(kind) {
    case 1: fields[1]=description?static_cast<const D3D12_CONSTANT_BUFFER_VIEW_DESC*>(description)->SizeInBytes:0;break;
    case 2: fields[1]=shader_resource_view_hash(resource,static_cast<const D3D12_SHADER_RESOURCE_VIEW_DESC*>(description));break;
    case 3: fields[1]=unordered_access_view_hash(resource,counter,static_cast<const D3D12_UNORDERED_ACCESS_VIEW_DESC*>(description));break;
    case 4: fields[1]=render_target_view_hash(resource,static_cast<const D3D12_RENDER_TARGET_VIEW_DESC*>(description));break;
    case 5: fields[1]=render_target_view_hash(resource,static_cast<const D3D12_DEPTH_STENCIL_VIEW_DESC*>(description));break;
    }
    return fnv1a(fields,sizeof(fields));
}

inline std::uint64_t descriptor_heap_summary(
    UINT count,
    ID3D12DescriptorHeap *const *descriptor_heaps) noexcept
{
    std::uint64_t summary_hash = 14695981039346656037ULL;
    if (descriptor_heaps == nullptr)
        return summary_hash;
    for (UINT index = 0; index < count; ++index)
    {
        if (descriptor_heaps[index] == nullptr)
            continue;
        const D3D12_DESCRIPTOR_HEAP_DESC desc = descriptor_heaps[index]->GetDesc();
        const std::uint64_t fields[] = {
            static_cast<std::uint64_t>(desc.Type),
            desc.NumDescriptors,
            static_cast<std::uint64_t>(desc.Flags),
            desc.NodeMask,
        };
        summary_hash ^= fnv1a(fields, sizeof(fields));
        summary_hash *= 1099511628211ULL;
    }
    return summary_hash;
}

inline std::uint64_t pipeline_cached_blob_size(ID3D12PipelineState *pipeline_state) noexcept
{
    if (pipeline_state == nullptr)
        return 0;
    ComPtr<ID3DBlob> cached_blob;
    return SUCCEEDED(pipeline_state->GetCachedBlob(&cached_blob)) && cached_blob != nullptr
        ? cached_blob->GetBufferSize()
        : 0;
}

inline std::size_t append_resource_signature(
    ID3D12Resource *resource,
    std::array<std::uint64_t, 16> &values) noexcept
{
    if (resource == nullptr)
    {
        values[0] = ~std::uint64_t{ 0 };
        return 1;
    }
    const D3D12_RESOURCE_DESC desc = resource->GetDesc();
    values[0] = static_cast<std::uint64_t>(desc.Dimension);
    values[1] = desc.Width;
    values[2] = desc.Height;
    values[3] = desc.DepthOrArraySize;
    values[4] = desc.MipLevels;
    values[5] = static_cast<std::uint64_t>(desc.Format);
    values[6] = static_cast<std::uint64_t>(desc.Flags);
    return 7;
}

inline bool same_resource_desc(
    const D3D12_RESOURCE_DESC &left,
    const D3D12_RESOURCE_DESC &right) noexcept
{
    return left.Dimension == right.Dimension && left.Alignment == right.Alignment &&
        left.Width == right.Width && left.Height == right.Height &&
        left.DepthOrArraySize == right.DepthOrArraySize && left.MipLevels == right.MipLevels &&
        left.Format == right.Format && left.SampleDesc.Count == right.SampleDesc.Count &&
        left.SampleDesc.Quality == right.SampleDesc.Quality && left.Layout == right.Layout &&
        left.Flags == right.Flags;
}

inline bool copy_compatible_resource_desc(
    const D3D12_RESOURCE_DESC &left,
    const D3D12_RESOURCE_DESC &right) noexcept
{
    // D3D12 CopyResource requires matching texture geometry, subresources,
    // format and samples. Heap alignment, layout and usage flags may differ
    // between a game resource and an equivalent cross-API shared surface.
    return left.Dimension == right.Dimension && left.Width == right.Width &&
        left.Height == right.Height && left.DepthOrArraySize == right.DepthOrArraySize &&
        left.MipLevels == right.MipLevels && left.Format == right.Format &&
        left.SampleDesc.Count == right.SampleDesc.Count &&
        left.SampleDesc.Quality == right.SampleDesc.Quality;
}

inline bool valid_runtime_capture_boundary(
    d3d12_runtime_action_kind kind,
    std::span<const std::uint64_t> values,
    ID3D12Resource *resource) noexcept
{
    if (resource == nullptr || !valid_runtime_capture_source_desc(resource->GetDesc()))
        return false;
    if (kind != d3d12_runtime_action_kind::transition_barrier)
        return true;
    // CopyResource operates on the complete texture. A subresource transition
    // or BEGIN/END_ONLY split barrier cannot safely bracket that injected copy.
    return values.size() == 11 &&
        values[7] == D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES &&
        values[10] == D3D12_RESOURCE_BARRIER_FLAG_NONE;
}

}
