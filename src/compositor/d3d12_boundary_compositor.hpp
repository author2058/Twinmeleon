#pragma once

#include "compositor_types.hpp"
#include "layout_animation.hpp"

#include <d3d12.h>
#include <wrl/client.h>

#include <array>
#include <cstddef>
#include <cstdint>

namespace twinmeleon
{
// GPU constant encoding is not the persisted display_mode value: the existing
// boundary shader uses 2 for Wipe, while the shared product enum uses 3.
constexpr std::uint32_t d3d12_boundary_shader_mode(display_mode mode) noexcept
{
    switch (mode)
    {
    case display_mode::full_a: return 1;
    case display_mode::side_by_side: return 3;
    case display_mode::crop_side_by_side: return 4;
    case display_mode::top_bottom: return 5;
    case display_mode::crop_top_bottom: return 6;
    case display_mode::crop_top_bottom_fill: return 7;
    case display_mode::wipe:
    case display_mode::legacy_split_50_50: return 2;
    case display_mode::full_b:
    default: return 0;
    }
}

enum class d3d12_boundary_failure_reason : std::uint8_t
{
    none,
    invalid_arguments,
    initialization,
    invalid_resource_contract,
    unsupported_format,
    descriptor_capacity_exhausted,
    alignment_buffer_creation,
    descriptor_heap_creation,
};

struct d3d12_boundary_settings
{
    display_mode mode = display_mode::full_b;
    float wipe_position = 0.5F;
    bool show_divider = true;
    bool automatic_alignment = true;
    bool alignment_enabled = true;
    bool flip_alignment_x = false;
    bool flip_alignment_y = false;
    bool use_constant_source = false;
    ID3D12Resource *constant_alignment_result = nullptr;
    float crop_position = 0.5F;
    // Select lane regions without transforming an already composed game scene.
    bool inputs_in_display_space = false;
    bool animate_layout=false;
    const layout_animation_frame* animation_override=nullptr;
};

struct d3d12_boundary_command_api
{
    using resource_barrier_fn = void(STDMETHODCALLTYPE *)(
        ID3D12GraphicsCommandList *, UINT, const D3D12_RESOURCE_BARRIER *);
    using set_pipeline_state_fn = void(STDMETHODCALLTYPE *)(
        ID3D12GraphicsCommandList *, ID3D12PipelineState *);
    using set_descriptor_heaps_fn = void(STDMETHODCALLTYPE *)(
        ID3D12GraphicsCommandList *, UINT, ID3D12DescriptorHeap *const *);
    using set_compute_root_signature_fn = void(STDMETHODCALLTYPE *)(
        ID3D12GraphicsCommandList *, ID3D12RootSignature *);
    using set_compute_root_descriptor_table_fn = void(STDMETHODCALLTYPE *)(
        ID3D12GraphicsCommandList *, UINT, D3D12_GPU_DESCRIPTOR_HANDLE);
    using set_compute_root_constants_fn = void(STDMETHODCALLTYPE *)(
        ID3D12GraphicsCommandList *, UINT, UINT, const void *, UINT);
    using dispatch_fn = void(STDMETHODCALLTYPE *)(ID3D12GraphicsCommandList *, UINT, UINT, UINT);

    resource_barrier_fn resource_barrier = nullptr;
    set_pipeline_state_fn set_pipeline_state = nullptr;
    set_descriptor_heaps_fn set_descriptor_heaps = nullptr;
    set_compute_root_signature_fn set_compute_root_signature = nullptr;
    set_compute_root_descriptor_table_fn set_compute_root_descriptor_table = nullptr;
    set_compute_root_constants_fn set_compute_root_constants = nullptr;
    dispatch_fn dispatch = nullptr;
    void (STDMETHODCALLTYPE *copy_buffer_region)(ID3D12GraphicsCommandList *,
        ID3D12Resource *, UINT64, ID3D12Resource *, UINT64, UINT64) = nullptr;
};

// Composes the comparison result at the selected effect boundary. The game can
// then apply every downstream post-effect to the already-composed image.
class d3d12_boundary_compositor
{
public:
    using queue_signal_fn = HRESULT(STDMETHODCALLTYPE *)(ID3D12CommandQueue *, ID3D12Fence *, UINT64);
    bool compose(
        ID3D12GraphicsCommandList *command_list,
        ID3D12Resource *a,
        ID3D12Resource *b_and_output,
        D3D12_RESOURCE_STATES output_state,
        const d3d12_boundary_settings &settings,
        const d3d12_boundary_command_api &commands) noexcept;
    bool compose_to(
        ID3D12GraphicsCommandList *command_list,
        ID3D12Resource *a,
        ID3D12Resource *b,
        D3D12_RESOURCE_STATES b_state,
        ID3D12Resource *output,
        D3D12_RESOURCE_STATES output_state,
        const d3d12_boundary_settings &settings,
        const d3d12_boundary_command_api &commands) noexcept;
    d3d12_boundary_failure_reason last_failure_reason() const noexcept;
    const layout_animation_frame& completed_layout()const{return layout_animation_.frame();}
    std::uint64_t descriptor_recycles() const noexcept;
    std::uint32_t descriptor_slots_used() const noexcept;
    void discard_recording(ID3D12GraphicsCommandList *command_list) noexcept;
    void finish_submission(
        ID3D12CommandQueue *queue,
        UINT command_list_count,
        ID3D12CommandList *const *command_lists,
        queue_signal_fn signal) noexcept;
    bool can_reset_after_queue_idle(ID3D12CommandQueue *queue) const noexcept;
    void reset() noexcept;

private:
    layout_animator layout_animation_;
    bool initialize(ID3D12Device *device) noexcept;
    static constexpr std::size_t descriptor_capacity = 64;
    static constexpr std::size_t pending_list_capacity = 8;
    static constexpr std::size_t tracked_queue_capacity = 4;
    static constexpr std::size_t no_queue = tracked_queue_capacity;

    struct descriptor_set
    {
        Microsoft::WRL::ComPtr<ID3D12Resource> a;
        Microsoft::WRL::ComPtr<ID3D12Resource> b;
        Microsoft::WRL::ComPtr<ID3D12Resource> output;
        Microsoft::WRL::ComPtr<ID3D12Resource> alignment_scores;
        Microsoft::WRL::ComPtr<ID3D12Resource> alignment_result;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> heap;
        std::array<ID3D12CommandList *, pending_list_capacity> pending_lists = {};
        std::size_t queue_index = no_queue;
        UINT64 retirement_value = 0;
        bool pinned = false;
    };

    struct tracked_queue
    {
        Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
        Microsoft::WRL::ComPtr<ID3D12Fence> fence;
        UINT64 next_value = 0;
    };

    Microsoft::WRL::ComPtr<ID3D12Device> device_;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> root_signature_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> reset_alignment_pipeline_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> score_alignment_pipeline_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> select_alignment_pipeline_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> compose_pipeline_;
    std::array<descriptor_set, descriptor_capacity> descriptor_sets_ = {};
    std::array<tracked_queue, tracked_queue_capacity> tracked_queues_ = {};
    UINT descriptor_increment_ = 0;
    std::uint64_t descriptor_recycles_ = 0;
    d3d12_boundary_failure_reason last_failure_reason_ =
        d3d12_boundary_failure_reason::none;
};
}
