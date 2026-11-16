#include "d3d12_boundary_compositor.hpp"
#include "graphics_surface_helpers.hpp"
#include "temporal_alignment_shader.hpp"
#include "../diagnostics/dual_nr_cost_probe.hpp"

#include <d3dcompiler.h>

#include <algorithm>
#include <array>
#include <cstring>

namespace
{
using Microsoft::WRL::ComPtr;

using twinmeleon::temporal_alignment_constants;
using twinmeleon::temporal_alignment_shader_source;
using twinmeleon::alignment_candidate_count;
using twinmeleon::alignment_result_count;

bool create_compute_pipeline(
    ID3D12Device *device,
    ID3D12RootSignature *root_signature,
    const char *entry_point,
    ComPtr<ID3D12PipelineState> &pipeline) noexcept
{
    ComPtr<ID3DBlob> shader;
    ComPtr<ID3DBlob> shader_errors;
    const HRESULT compile_result = D3DCompile(
        temporal_alignment_shader_source,
        std::strlen(temporal_alignment_shader_source),
        "Twinmeleon D3D12 boundary compositor",
        nullptr,
        nullptr,
        entry_point,
        "cs_5_0",
        D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3,
        0,
        &shader,
        &shader_errors);
    if (FAILED(compile_result) || shader == nullptr)
    {
        if (shader_errors != nullptr)
            OutputDebugStringA(static_cast<const char *>(shader_errors->GetBufferPointer()));
        return false;
    }

    D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline_desc = {};
    pipeline_desc.pRootSignature = root_signature;
    pipeline_desc.CS = { shader->GetBufferPointer(), shader->GetBufferSize() };
    return SUCCEEDED(device->CreateComputePipelineState(&pipeline_desc, IID_PPV_ARGS(&pipeline)));
}

bool create_uav_buffer(
    ID3D12Device *device,
    std::uint32_t element_count,
    ComPtr<ID3D12Resource> &resource) noexcept
{
    D3D12_HEAP_PROPERTIES heap = {};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    heap.CreationNodeMask = 1;
    heap.VisibleNodeMask = 1;

    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = static_cast<UINT64>(element_count) * sizeof(std::uint32_t);
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    return SUCCEEDED(device->CreateCommittedResource(
        &heap,
        D3D12_HEAP_FLAG_NONE,
        &desc,
        D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
        nullptr,
        IID_PPV_ARGS(&resource)));
}

bool complete_command_api(const twinmeleon::d3d12_boundary_command_api &commands) noexcept
{
    return commands.resource_barrier != nullptr && commands.set_pipeline_state != nullptr &&
        commands.set_descriptor_heaps != nullptr && commands.set_compute_root_signature != nullptr &&
        commands.set_compute_root_descriptor_table != nullptr &&
        commands.set_compute_root_constants != nullptr && commands.dispatch != nullptr;
}
} // namespace

namespace twinmeleon
{
bool d3d12_boundary_compositor::initialize(ID3D12Device *device) noexcept
{
    if (device == nullptr)
        return false;
    if (device_.Get() == device && root_signature_ != nullptr && reset_alignment_pipeline_ != nullptr &&
        score_alignment_pipeline_ != nullptr && select_alignment_pipeline_ != nullptr &&
        compose_pipeline_ != nullptr)
    {
        return true;
    }

    reset();

    D3D12_DESCRIPTOR_RANGE ranges[2] = {};
    ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    ranges[0].NumDescriptors = 2;
    ranges[0].BaseShaderRegister = 0;
    ranges[0].RegisterSpace = 0;
    ranges[0].OffsetInDescriptorsFromTableStart = 0;
    ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
    ranges[1].NumDescriptors = 3;
    ranges[1].BaseShaderRegister = 0;
    ranges[1].RegisterSpace = 0;
    ranges[1].OffsetInDescriptorsFromTableStart = 0;

    D3D12_ROOT_PARAMETER parameters[3] = {};
    parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[0].DescriptorTable.NumDescriptorRanges = 1;
    parameters[0].DescriptorTable.pDescriptorRanges = &ranges[0];
    parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[1].DescriptorTable.NumDescriptorRanges = 1;
    parameters[1].DescriptorTable.pDescriptorRanges = &ranges[1];
    parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[2].Constants.ShaderRegister = 0;
    parameters[2].Constants.RegisterSpace = 0;
    parameters[2].Constants.Num32BitValues = sizeof(temporal_alignment_constants) / sizeof(std::uint32_t);
    parameters[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    D3D12_STATIC_SAMPLER_DESC sampler = {};
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MipLODBias = 0.0F;
    sampler.MaxAnisotropy = 1;
    sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    sampler.BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_BLACK;
    sampler.MinLOD = 0.0F;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;
    sampler.ShaderRegister = 0;
    sampler.RegisterSpace = 0;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    const D3D12_ROOT_SIGNATURE_DESC root_desc = {
        static_cast<UINT>(std::size(parameters)),
        parameters,
        1,
        &sampler,
        D3D12_ROOT_SIGNATURE_FLAG_NONE,
    };
    ComPtr<ID3DBlob> serialized_root;
    ComPtr<ID3DBlob> root_errors;
    if (FAILED(D3D12SerializeRootSignature(
            &root_desc, D3D_ROOT_SIGNATURE_VERSION_1, &serialized_root, &root_errors)) ||
        serialized_root == nullptr)
    {
        if (root_errors != nullptr)
            OutputDebugStringA(static_cast<const char *>(root_errors->GetBufferPointer()));
        return false;
    }
    if (FAILED(device->CreateRootSignature(
            0,
            serialized_root->GetBufferPointer(),
            serialized_root->GetBufferSize(),
            IID_PPV_ARGS(&root_signature_))))
    {
        reset();
        return false;
    }

    if (!create_compute_pipeline(
            device, root_signature_.Get(), "reset_alignment", reset_alignment_pipeline_) ||
        !create_compute_pipeline(
            device, root_signature_.Get(), "score_alignment", score_alignment_pipeline_) ||
        !create_compute_pipeline(
            device, root_signature_.Get(), "select_alignment", select_alignment_pipeline_) ||
        !create_compute_pipeline(device, root_signature_.Get(), "compose_main", compose_pipeline_))
    {
        reset();
        return false;
    }

    descriptor_increment_ = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    device_ = device;
    return descriptor_increment_ != 0;
}

bool d3d12_boundary_compositor::compose(
    ID3D12GraphicsCommandList *command_list,
    ID3D12Resource *a,
    ID3D12Resource *b_and_output,
    D3D12_RESOURCE_STATES output_state,
    const d3d12_boundary_settings &settings,
    const d3d12_boundary_command_api &commands) noexcept
{
    return compose_to(
        command_list,
        a,
        b_and_output,
        output_state,
        b_and_output,
        output_state,
        settings,
        commands);
}

bool d3d12_boundary_compositor::compose_to(
    ID3D12GraphicsCommandList *command_list,
    ID3D12Resource *a,
    ID3D12Resource *b,
    D3D12_RESOURCE_STATES b_state,
    ID3D12Resource *output,
    D3D12_RESOURCE_STATES output_state,
    const d3d12_boundary_settings &settings,
    const d3d12_boundary_command_api &commands) noexcept
{
    last_failure_reason_ = d3d12_boundary_failure_reason::none;
    layout_animation_frame animation;
    if(settings.animation_override)animation=*settings.animation_override;
    else if(settings.animate_layout && output) {
        const auto shape=output->GetDesc();
        animation=layout_animation_.sample(player_pair_layout(settings.mode),settings.wipe_position,settings.crop_position,static_cast<float>(shape.Width)/shape.Height);
    }
    if (settings.mode == display_mode::full_b && !animation.active)
        return true;
    if (command_list == nullptr || a == nullptr || b == nullptr || output == nullptr ||
        !complete_command_api(commands))
    {
        last_failure_reason_ = d3d12_boundary_failure_reason::invalid_arguments;
        return false;
    }

    ngx_cost::Scope init_cost(ngx_cost::compose_cpu_init);
    ComPtr<ID3D12Device> device;
    if (FAILED(command_list->GetDevice(IID_PPV_ARGS(&device))) || !initialize(device.Get()))
    {
        last_failure_reason_ = d3d12_boundary_failure_reason::initialization;
        return false;
    }

    init_cost.Stop();
    const D3D12_RESOURCE_DESC a_desc = a->GetDesc();
    const D3D12_RESOURCE_DESC b_desc = b->GetDesc();
    const D3D12_RESOURCE_DESC output_desc = output->GetDesc();
    if (a_desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
        b_desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
        output_desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
        a_desc.DepthOrArraySize != 1 || b_desc.DepthOrArraySize != 1 ||
        output_desc.DepthOrArraySize != 1 || a_desc.MipLevels != 1 || b_desc.MipLevels != 1 ||
        output_desc.MipLevels != 1 || a_desc.SampleDesc.Count != 1 ||
        b_desc.SampleDesc.Count != 1 || output_desc.SampleDesc.Count != 1 ||
        b_desc.Width != output_desc.Width || b_desc.Height != output_desc.Height ||
        (output_desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) == 0 ||
        (b == output && d3d12_boundary_shader_mode(settings.mode) > 2))
    {
        last_failure_reason_ = d3d12_boundary_failure_reason::invalid_resource_contract;
        return false;
    }

    const DXGI_FORMAT a_format = compatible_view_format(a_desc.Format);
    const DXGI_FORMAT b_format = compatible_view_format(b_desc.Format);
    const DXGI_FORMAT output_format = compatible_view_format(output_desc.Format);
    D3D12_FEATURE_DATA_FORMAT_SUPPORT a_support = { a_format };
    D3D12_FEATURE_DATA_FORMAT_SUPPORT b_support = { b_format };
    D3D12_FEATURE_DATA_FORMAT_SUPPORT output_support = { output_format };
    ngx_cost::Scope format_cost(ngx_cost::compose_cpu_formats);
    if (FAILED(device->CheckFeatureSupport(
            D3D12_FEATURE_FORMAT_SUPPORT, &a_support, sizeof(a_support))) ||
        FAILED(device->CheckFeatureSupport(
            D3D12_FEATURE_FORMAT_SUPPORT, &b_support, sizeof(b_support))) ||
        FAILED(device->CheckFeatureSupport(
            D3D12_FEATURE_FORMAT_SUPPORT, &output_support, sizeof(output_support))) ||
        (a_support.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE) == 0 ||
        (b_support.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_LOAD) == 0 ||
        (output_support.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_STORE) == 0)
    {
        last_failure_reason_ = d3d12_boundary_failure_reason::unsupported_format;
        return false;
    }

    format_cost.Stop();
    ngx_cost::Scope descriptor_cost(ngx_cost::compose_cpu_descriptors);
    descriptor_set *descriptors = nullptr;
    descriptor_set *available = nullptr;
    descriptor_set *empty = nullptr;
    for (descriptor_set &candidate : descriptor_sets_)
    {
        if (candidate.a.Get() == a && candidate.b.Get() == b &&
            candidate.output.Get() == output && candidate.heap != nullptr)
        {
            descriptors = &candidate;
            break;
        }
        if (empty == nullptr && candidate.heap == nullptr)
            empty = &candidate;
        if (available == nullptr && !candidate.pinned &&
            candidate.queue_index < tracked_queues_.size() &&
            candidate.retirement_value != 0 &&
            std::all_of(candidate.pending_lists.begin(), candidate.pending_lists.end(),
                [](ID3D12CommandList *list) { return list == nullptr; }) &&
            tracked_queues_[candidate.queue_index].fence != nullptr)
        {
            const UINT64 completed =
                tracked_queues_[candidate.queue_index].fence->GetCompletedValue();
            if (completed != UINT64_MAX && completed >= candidate.retirement_value)
                available = &candidate;
        }
    }
    if (descriptors == nullptr)
        descriptors = available != nullptr ? available : empty;
    if (descriptors == nullptr)
    {
        last_failure_reason_ = d3d12_boundary_failure_reason::descriptor_capacity_exhausted;
        return false;
    }
    if (descriptors->a.Get() != a || descriptors->b.Get() != b ||
        descriptors->output.Get() != output || descriptors->heap == nullptr)
    {
        const bool recycling = descriptors->heap != nullptr;
        if(ngx_cost::Enabled()) {
            ngx_cost::Add(ngx_cost::compose_binding_update,0);
            if(!recycling)ngx_cost::Add(ngx_cost::compose_slot_allocate,0);
        }
        // A recycled slot has completed its queue fence and has no pending list.
        // Its fixed-size heap and scratch buffers remain valid for new bindings.
        descriptors->output.Reset();
        descriptors->b.Reset();
        descriptors->a.Reset();
        descriptors->queue_index = no_queue;
        descriptors->retirement_value = 0;
        if ((!descriptors->alignment_scores && !create_uav_buffer(device.Get(), alignment_candidate_count, descriptors->alignment_scores)) ||
            (!descriptors->alignment_result && !create_uav_buffer(device.Get(), alignment_result_count, descriptors->alignment_result)))
        {
            last_failure_reason_ = d3d12_boundary_failure_reason::alignment_buffer_creation;
            return false;
        }

        D3D12_DESCRIPTOR_HEAP_DESC heap_desc = {};
        heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heap_desc.NumDescriptors = 5;
        heap_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (!descriptors->heap && FAILED(device->CreateDescriptorHeap(&heap_desc, IID_PPV_ARGS(&descriptors->heap))))
        {
            last_failure_reason_ = d3d12_boundary_failure_reason::descriptor_heap_creation;
            return false;
        }

        D3D12_CPU_DESCRIPTOR_HANDLE cpu = descriptors->heap->GetCPUDescriptorHandleForHeapStart();
        D3D12_SHADER_RESOURCE_VIEW_DESC srv_desc = {};
        srv_desc.Format = a_format;
        srv_desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv_desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv_desc.Texture2D.MipLevels = 1;
        device->CreateShaderResourceView(a, &srv_desc, cpu);
        cpu.ptr += descriptor_increment_;
        srv_desc.Format = b_format;
        device->CreateShaderResourceView(b, &srv_desc, cpu);
        cpu.ptr += descriptor_increment_;

        D3D12_UNORDERED_ACCESS_VIEW_DESC uav_desc = {};
        uav_desc.Format = output_format;
        uav_desc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        device->CreateUnorderedAccessView(output, nullptr, &uav_desc, cpu);
        cpu.ptr += descriptor_increment_;

        uav_desc = {};
        uav_desc.Format = DXGI_FORMAT_R32_UINT;
        uav_desc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
        uav_desc.Buffer.NumElements = alignment_candidate_count;
        device->CreateUnorderedAccessView(descriptors->alignment_scores.Get(), nullptr, &uav_desc, cpu);
        cpu.ptr += descriptor_increment_;

        uav_desc.Buffer.NumElements = alignment_result_count;
        device->CreateUnorderedAccessView(descriptors->alignment_result.Get(), nullptr, &uav_desc, cpu);
        descriptors->a = a;
        descriptors->b = b;
        descriptors->output = output;
        if (recycling)
            ++descriptor_recycles_;
    }

    ID3D12CommandList *const recorded_list = command_list;
    if (std::find(descriptors->pending_lists.begin(), descriptors->pending_lists.end(), recorded_list) ==
        descriptors->pending_lists.end())
    {
        auto free_pending = std::find(
            descriptors->pending_lists.begin(), descriptors->pending_lists.end(), nullptr);
        if (free_pending != descriptors->pending_lists.end())
            *free_pending = recorded_list;
        else
            descriptors->pinned = true; // Still usable for the same binding; never evict it.
    }

    descriptor_cost.Stop();
    ngx_cost::Scope commands_cost(ngx_cost::compose_cpu_commands);
    const bool alignment_search_required = settings.alignment_enabled && !settings.use_constant_source;
    // Transformed B needs an immutable SRV, even with alignment disabled.
    const bool b_sampling_required = alignment_search_required || d3d12_boundary_shader_mode(settings.mode) > 2;
    const bool alignment_enabled = settings.alignment_enabled &&
        (!settings.use_constant_source || settings.constant_alignment_result != nullptr);
    const bool in_place = b == output;

    std::array<D3D12_RESOURCE_BARRIER, 3> before = {};
    UINT before_count = 0;
    {
        D3D12_RESOURCE_BARRIER &barrier = before[before_count++];
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = a;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    }
    if (in_place)
    {
        const D3D12_RESOURCE_STATES initial_output_target = alignment_search_required
            ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
            : D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        if (output_state != initial_output_target)
        {
            D3D12_RESOURCE_BARRIER &barrier = before[before_count++];
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition.pResource = output;
            barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            barrier.Transition.StateBefore = output_state;
            barrier.Transition.StateAfter = initial_output_target;
        }
    }
    else
    {
        if (b_sampling_required && b_state != D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)
        {
            D3D12_RESOURCE_BARRIER &barrier = before[before_count++];
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition.pResource = b;
            barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            barrier.Transition.StateBefore = b_state;
            barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        }
        if (output_state != D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
        {
            D3D12_RESOURCE_BARRIER &barrier = before[before_count++];
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition.pResource = output;
            barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            barrier.Transition.StateBefore = output_state;
            barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        }
    }
    commands.resource_barrier(command_list, before_count, before.data());

    ID3D12DescriptorHeap *heaps[] = { descriptors->heap.Get() };
    commands.set_descriptor_heaps(command_list, 1, heaps);
    commands.set_compute_root_signature(command_list, root_signature_.Get());
    D3D12_GPU_DESCRIPTOR_HANDLE gpu = descriptors->heap->GetGPUDescriptorHandleForHeapStart();
    commands.set_compute_root_descriptor_table(command_list, 0, gpu);
    gpu.ptr += descriptor_increment_ * 2ULL;
    commands.set_compute_root_descriptor_table(command_list, 1, gpu);

    const float position = std::clamp(settings.wipe_position, 0.0F, 1.0F);
    const temporal_alignment_constants constants = {
        d3d12_boundary_shader_mode(settings.mode),
        animation.active && animation.overlap==layout_overlap::wipe?animation.divider:position,
        settings.show_divider && position > 0.0F && position < 1.0F ? 1U : 0U,
        static_cast<std::uint32_t>(output_desc.Width),
        output_desc.Height,
        static_cast<std::uint32_t>(a_desc.Width),
        a_desc.Height,
        settings.automatic_alignment ? 1U : 0U,
        alignment_enabled ? 1U : 0U,
        settings.flip_alignment_x ? 1U : 0U,
        settings.flip_alignment_y ? 1U : 0U,
        alignment_minimum_improvement,
        std::clamp(settings.crop_position, 0.0F, 1.0F),
        settings.inputs_in_display_space ? 1U : 0U,
        animation.active?1u:0u,static_cast<std::uint32_t>(animation.overlap),animation.current,
    };
    commands.set_compute_root_constants(command_list, 2, sizeof(constants) / sizeof(std::uint32_t), &constants, 0);

    if (alignment_enabled && settings.use_constant_source)
    {
        if (commands.copy_buffer_region == nullptr)
        {
            last_failure_reason_ = d3d12_boundary_failure_reason::invalid_arguments;
            return false;
        }
        std::array<D3D12_RESOURCE_BARRIER, 2> barriers = {};
        for (auto &barrier : barriers)
        {
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        }
        barriers[0].Transition.pResource = settings.constant_alignment_result;
        barriers[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        barriers[1].Transition.pResource = descriptors->alignment_result.Get();
        barriers[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
        commands.resource_barrier(command_list, 2, barriers.data());
        commands.copy_buffer_region(command_list, descriptors->alignment_result.Get(), 0,
            settings.constant_alignment_result, 0, 16);
        for (auto &barrier : barriers)
            std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        commands.resource_barrier(command_list, 2, barriers.data());
    }

    if (alignment_search_required)
    {
        commands.set_pipeline_state(command_list, reset_alignment_pipeline_.Get());
        commands.dispatch(command_list, (alignment_candidate_count + 63U) / 64U, 1, 1);

        std::array<D3D12_RESOURCE_BARRIER, 2> reset_barriers = {};
        reset_barriers[0].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        reset_barriers[0].UAV.pResource = descriptors->alignment_scores.Get();
        reset_barriers[1].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        reset_barriers[1].UAV.pResource = descriptors->alignment_result.Get();
        commands.resource_barrier(command_list, static_cast<UINT>(reset_barriers.size()), reset_barriers.data());

        commands.set_pipeline_state(command_list, score_alignment_pipeline_.Get());
        commands.dispatch(
            command_list,
            (alignment_sample_width + 7U) / 8U,
            (alignment_sample_height + 7U) / 8U,
            alignment_candidate_count);

        D3D12_RESOURCE_BARRIER score_barrier = {};
        score_barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        score_barrier.UAV.pResource = descriptors->alignment_scores.Get();
        commands.resource_barrier(command_list, 1, &score_barrier);

        commands.set_pipeline_state(command_list, select_alignment_pipeline_.Get());
        commands.dispatch(command_list, 1, 1, 1);

        std::array<D3D12_RESOURCE_BARRIER, 2> selection_barriers = {};
        selection_barriers[0].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        selection_barriers[0].UAV.pResource = descriptors->alignment_result.Get();
        selection_barriers[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        selection_barriers[1].Transition.pResource = output;
        selection_barriers[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        selection_barriers[1].Transition.StateBefore = in_place
            ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
            : D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        selection_barriers[1].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        commands.resource_barrier(command_list, in_place ? 2U : 1U, selection_barriers.data());
    }

    commands.set_pipeline_state(command_list, compose_pipeline_.Get());
    commands.dispatch(
        command_list,
        (constants.width + 7U) / 8U,
        (constants.height + 7U) / 8U,
        1);

    std::array<D3D12_RESOURCE_BARRIER, 4> after = {};
    UINT after_count = 0;
    {
        D3D12_RESOURCE_BARRIER &barrier = after[after_count++];
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        barrier.UAV.pResource = output;
    }
    {
        D3D12_RESOURCE_BARRIER &barrier = after[after_count++];
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = a;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
    }
    if (!in_place && b_sampling_required &&
        b_state != D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)
    {
        D3D12_RESOURCE_BARRIER &barrier = after[after_count++];
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = b;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        barrier.Transition.StateAfter = b_state;
    }
    if (output_state != D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
    {
        D3D12_RESOURCE_BARRIER &barrier = after[after_count++];
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = output;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        barrier.Transition.StateAfter = output_state;
    }
    commands.resource_barrier(command_list, after_count, after.data());
    return true;
}

d3d12_boundary_failure_reason d3d12_boundary_compositor::last_failure_reason() const noexcept
{
    return last_failure_reason_;
}

std::uint64_t d3d12_boundary_compositor::descriptor_recycles() const noexcept
{
    return descriptor_recycles_;
}

std::uint32_t d3d12_boundary_compositor::descriptor_slots_used() const noexcept
{
    return static_cast<std::uint32_t>(std::count_if(
        descriptor_sets_.begin(), descriptor_sets_.end(),
        [](const descriptor_set &descriptors) { return descriptors.heap != nullptr; }));
}

void d3d12_boundary_compositor::discard_recording(
    ID3D12GraphicsCommandList *command_list) noexcept
{
    for (descriptor_set &descriptors : descriptor_sets_)
    {
        for (ID3D12CommandList *&pending : descriptors.pending_lists)
        {
            if (pending == command_list)
                pending = nullptr;
        }
    }
}

void d3d12_boundary_compositor::finish_submission(
    ID3D12CommandQueue *queue,
    UINT command_list_count,
    ID3D12CommandList *const *command_lists,
    queue_signal_fn signal) noexcept
{
    if (queue == nullptr || command_lists == nullptr || command_list_count == 0)
        return;

    bool has_descriptors = false;
    for (const descriptor_set &descriptors : descriptor_sets_)
    {
        for (ID3D12CommandList *pending : descriptors.pending_lists)
        {
            if (pending != nullptr &&
                std::find(command_lists, command_lists + command_list_count, pending) !=
                    command_lists + command_list_count)
            {
                has_descriptors = true;
                break;
            }
        }
        if (has_descriptors)
            break;
    }
    if (!has_descriptors)
        return;

    std::size_t queue_index = no_queue;
    for (std::size_t index = 0; index < tracked_queues_.size(); ++index)
    {
        if (tracked_queues_[index].queue.Get() == queue)
        {
            queue_index = index;
            break;
        }
        if (queue_index == no_queue && tracked_queues_[index].queue == nullptr)
            queue_index = index;
    }
    if (queue_index < tracked_queues_.size() && tracked_queues_[queue_index].queue == nullptr)
    {
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        Microsoft::WRL::ComPtr<ID3D12Fence> fence;
        if (SUCCEEDED(queue->GetDevice(IID_PPV_ARGS(&device))) &&
            SUCCEEDED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))))
        {
            tracked_queues_[queue_index].fence = fence;
            tracked_queues_[queue_index].queue = queue;
        }
        else
            queue_index = no_queue;
    }
    UINT64 retirement_value = 0;
    if (queue_index < tracked_queues_.size() && signal != nullptr)
    {
        tracked_queue &tracked = tracked_queues_[queue_index];
        const UINT64 next = tracked.next_value + 1;
        if (next != 0 && SUCCEEDED(signal(queue, tracked.fence.Get(), next)))
        {
            tracked.next_value = next;
            retirement_value = next;
        }
    }

    for (descriptor_set &descriptors : descriptor_sets_)
    {
        bool submitted = false;
        for (ID3D12CommandList *&pending : descriptors.pending_lists)
        {
            if (pending != nullptr &&
                std::find(command_lists, command_lists + command_list_count, pending) !=
                    command_lists + command_list_count)
            {
                pending = nullptr;
                submitted = true;
            }
        }
        if (!submitted)
            continue;
        if (retirement_value == 0 ||
            (descriptors.queue_index != no_queue && descriptors.queue_index != queue_index))
        {
            descriptors.pinned = true;
        }
        else
        {
            descriptors.queue_index = queue_index;
            descriptors.retirement_value = retirement_value;
        }
    }
}

bool d3d12_boundary_compositor::can_reset_after_queue_idle(
    ID3D12CommandQueue *queue) const noexcept
{
    if (queue == nullptr)
        return false;
    for (const descriptor_set &descriptors : descriptor_sets_)
    {
        if (std::any_of(descriptors.pending_lists.begin(), descriptors.pending_lists.end(),
                [](ID3D12CommandList *list) { return list != nullptr; }))
            return false;
        if (descriptors.queue_index != no_queue &&
            tracked_queues_[descriptors.queue_index].queue.Get() != queue)
            return false;
        if (descriptors.pinned)
            return false;
    }
    return true;
}

void d3d12_boundary_compositor::reset() noexcept
{
    last_failure_reason_ = d3d12_boundary_failure_reason::none;
    descriptor_increment_ = 0;
    descriptor_recycles_ = 0;
    for (descriptor_set &descriptors : descriptor_sets_)
    {
        descriptors.pending_lists.fill(nullptr);
        descriptors.queue_index = no_queue;
        descriptors.retirement_value = 0;
        descriptors.pinned = false;
        descriptors.heap.Reset();
        descriptors.alignment_result.Reset();
        descriptors.alignment_scores.Reset();
        descriptors.output.Reset();
        descriptors.b.Reset();
        descriptors.a.Reset();
    }
    for (tracked_queue &tracked : tracked_queues_)
    {
        tracked.queue.Reset();
        tracked.fence.Reset();
        tracked.next_value = 0;
    }
    compose_pipeline_.Reset();
    select_alignment_pipeline_.Reset();
    score_alignment_pipeline_.Reset();
    reset_alignment_pipeline_.Reset();
    root_signature_.Reset();
    device_.Reset();
}
}
