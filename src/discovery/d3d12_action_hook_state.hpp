#pragma once

#include "d3d12_action_recorder.hpp"

#include <Windows.h>
#include <atomic>

namespace twinmeleon
{
 d3d12_jitter_command_api d3d12_jitter_commands() noexcept;
inline std::atomic<d3d12_action_recorder *> active_recorder = nullptr;
inline thread_local bool suppress_device_observation = false;
inline thread_local bool generic_observer_probe_active = false;

class scoped_device_observation_suppression
{
public:
    scoped_device_observation_suppression() noexcept
        : previous_(suppress_device_observation)
    {
        suppress_device_observation = true;
    }

    ~scoped_device_observation_suppression()
    {
        suppress_device_observation = previous_;
    }

private:
    bool previous_ = false;
};

class scoped_generic_observer_probe
{
public:
    scoped_generic_observer_probe() noexcept
        : previous_(generic_observer_probe_active)
    {
        generic_observer_probe_active = true;
    }

    ~scoped_generic_observer_probe()
    {
        generic_observer_probe_active = previous_;
    }

private:
    bool previous_ = false;
};

using close_fn = HRESULT(STDMETHODCALLTYPE *)(ID3D12GraphicsCommandList *);
using reset_fn = HRESULT(STDMETHODCALLTYPE *)(
    ID3D12GraphicsCommandList *, ID3D12CommandAllocator *, ID3D12PipelineState *);
using clear_state_fn = void(STDMETHODCALLTYPE *)(ID3D12GraphicsCommandList *, ID3D12PipelineState *);
using set_pipeline_state_fn = void(STDMETHODCALLTYPE *)(ID3D12GraphicsCommandList *, ID3D12PipelineState *);
using set_descriptor_heaps_fn = void(STDMETHODCALLTYPE *)(
    ID3D12GraphicsCommandList *, UINT, ID3D12DescriptorHeap *const *);
using set_compute_root_signature_fn = void(STDMETHODCALLTYPE *)(ID3D12GraphicsCommandList *, ID3D12RootSignature *);
using set_compute_root_descriptor_table_fn = void(STDMETHODCALLTYPE *)(
    ID3D12GraphicsCommandList *, UINT, D3D12_GPU_DESCRIPTOR_HANDLE);
using set_compute_root_constant_fn = void(STDMETHODCALLTYPE *)(ID3D12GraphicsCommandList *, UINT, UINT, UINT);
using set_compute_root_constants_fn = void(STDMETHODCALLTYPE *)(
    ID3D12GraphicsCommandList *, UINT, UINT, const void *, UINT);
using set_compute_root_view_fn = void(STDMETHODCALLTYPE *)(
    ID3D12GraphicsCommandList *, UINT, D3D12_GPU_VIRTUAL_ADDRESS);
using draw_instanced_fn = void(STDMETHODCALLTYPE *)(
    ID3D12GraphicsCommandList *, UINT, UINT, UINT, UINT);
using draw_indexed_instanced_fn = void(STDMETHODCALLTYPE *)(
    ID3D12GraphicsCommandList *, UINT, UINT, UINT, INT, UINT);
using set_render_targets_fn = void(STDMETHODCALLTYPE *)(
    ID3D12GraphicsCommandList *, UINT, const D3D12_CPU_DESCRIPTOR_HANDLE *, BOOL,
    const D3D12_CPU_DESCRIPTOR_HANDLE *);
using clear_render_target_view_fn = void(STDMETHODCALLTYPE *)(
    ID3D12GraphicsCommandList *, D3D12_CPU_DESCRIPTOR_HANDLE, const FLOAT[4], UINT,
    const D3D12_RECT *);
using clear_depth_stencil_view_fn = void(STDMETHODCALLTYPE *)(
    ID3D12GraphicsCommandList *, D3D12_CPU_DESCRIPTOR_HANDLE, D3D12_CLEAR_FLAGS, FLOAT,
    UINT8, UINT, const D3D12_RECT *);
using dispatch_fn = void(STDMETHODCALLTYPE *)(ID3D12GraphicsCommandList *, UINT, UINT, UINT);
using execute_indirect_fn = void(STDMETHODCALLTYPE *)(ID3D12GraphicsCommandList *,
    ID3D12CommandSignature *, UINT, ID3D12Resource *, UINT64, ID3D12Resource *, UINT64);
using dispatch_rays_fn = void(STDMETHODCALLTYPE *)(ID3D12GraphicsCommandList4 *, const D3D12_DISPATCH_RAYS_DESC *);
using copy_buffer_region_fn = void(STDMETHODCALLTYPE *)(
    ID3D12GraphicsCommandList *, ID3D12Resource *, UINT64, ID3D12Resource *, UINT64, UINT64);
using copy_texture_region_fn = void(STDMETHODCALLTYPE *)(
    ID3D12GraphicsCommandList *, const D3D12_TEXTURE_COPY_LOCATION *, UINT, UINT, UINT,
    const D3D12_TEXTURE_COPY_LOCATION *, const D3D12_BOX *);
using copy_resource_fn = void(STDMETHODCALLTYPE *)(ID3D12GraphicsCommandList *, ID3D12Resource *, ID3D12Resource *);
using resolve_subresource_fn = void(STDMETHODCALLTYPE *)(
    ID3D12GraphicsCommandList *, ID3D12Resource *, UINT, ID3D12Resource *, UINT, DXGI_FORMAT);
using resource_barrier_fn = void(STDMETHODCALLTYPE *)(
    ID3D12GraphicsCommandList *, UINT, const D3D12_RESOURCE_BARRIER *);
using clear_uav_uint_fn = void(STDMETHODCALLTYPE *)(
    ID3D12GraphicsCommandList *, D3D12_GPU_DESCRIPTOR_HANDLE, D3D12_CPU_DESCRIPTOR_HANDLE,
    ID3D12Resource *, const UINT[4], UINT, const D3D12_RECT *);
using clear_uav_float_fn = void(STDMETHODCALLTYPE *)(
    ID3D12GraphicsCommandList *, D3D12_GPU_DESCRIPTOR_HANDLE, D3D12_CPU_DESCRIPTOR_HANDLE,
    ID3D12Resource *, const FLOAT[4], UINT, const D3D12_RECT *);
using marker_fn = void(STDMETHODCALLTYPE *)(ID3D12GraphicsCommandList *, UINT, const void *, UINT);
using end_event_fn = void(STDMETHODCALLTYPE *)(ID3D12GraphicsCommandList *);
using meta_command_fn = void(STDMETHODCALLTYPE *)(
    ID3D12GraphicsCommandList4 *, ID3D12MetaCommand *, const void *, SIZE_T);
using execute_command_lists_fn = void(STDMETHODCALLTYPE *)(
    ID3D12CommandQueue *, UINT, ID3D12CommandList *const *);
using queue_signal_fn = HRESULT(STDMETHODCALLTYPE *)(ID3D12CommandQueue *, ID3D12Fence *, UINT64);
using present_fn = HRESULT(STDMETHODCALLTYPE *)(IDXGISwapChain *, UINT, UINT);
using create_graphics_pipeline_state_fn = HRESULT(STDMETHODCALLTYPE *)(
    ID3D12Device *, const D3D12_GRAPHICS_PIPELINE_STATE_DESC *, REFIID, void **);
using create_compute_pipeline_state_fn = HRESULT(STDMETHODCALLTYPE *)(
    ID3D12Device *, const D3D12_COMPUTE_PIPELINE_STATE_DESC *, REFIID, void **);
using create_descriptor_heap_fn = HRESULT(STDMETHODCALLTYPE *)(
    ID3D12Device *, const D3D12_DESCRIPTOR_HEAP_DESC *, REFIID, void **);
using create_root_signature_fn = HRESULT(STDMETHODCALLTYPE *)(
    ID3D12Device *, UINT, const void *, SIZE_T, REFIID, void **);
using create_constant_buffer_view_fn = void(STDMETHODCALLTYPE *)(
    ID3D12Device *, const D3D12_CONSTANT_BUFFER_VIEW_DESC *, D3D12_CPU_DESCRIPTOR_HANDLE);
using create_shader_resource_view_fn = void(STDMETHODCALLTYPE *)(
    ID3D12Device *, ID3D12Resource *, const D3D12_SHADER_RESOURCE_VIEW_DESC *,
    D3D12_CPU_DESCRIPTOR_HANDLE);
using create_unordered_access_view_fn = void(STDMETHODCALLTYPE *)(
    ID3D12Device *, ID3D12Resource *, ID3D12Resource *,
    const D3D12_UNORDERED_ACCESS_VIEW_DESC *, D3D12_CPU_DESCRIPTOR_HANDLE);
using create_render_target_view_fn = void(STDMETHODCALLTYPE *)(
    ID3D12Device *, ID3D12Resource *, const D3D12_RENDER_TARGET_VIEW_DESC *,
    D3D12_CPU_DESCRIPTOR_HANDLE);
using create_depth_stencil_view_fn = void(STDMETHODCALLTYPE *)(
    ID3D12Device *, ID3D12Resource *, const D3D12_DEPTH_STENCIL_VIEW_DESC *,
    D3D12_CPU_DESCRIPTOR_HANDLE);
using copy_descriptors_fn = void(STDMETHODCALLTYPE *)(
    ID3D12Device *, UINT, const D3D12_CPU_DESCRIPTOR_HANDLE *, const UINT *, UINT,
    const D3D12_CPU_DESCRIPTOR_HANDLE *, const UINT *, D3D12_DESCRIPTOR_HEAP_TYPE);
using copy_descriptors_simple_fn = void(STDMETHODCALLTYPE *)(
    ID3D12Device *, UINT, D3D12_CPU_DESCRIPTOR_HANDLE, D3D12_CPU_DESCRIPTOR_HANDLE,
    D3D12_DESCRIPTOR_HEAP_TYPE);

inline close_fn original_close = nullptr;
inline reset_fn original_reset = nullptr;
inline clear_state_fn original_clear_state = nullptr;
inline set_pipeline_state_fn original_set_pipeline_state = nullptr;
inline set_descriptor_heaps_fn original_set_descriptor_heaps = nullptr;
inline set_compute_root_signature_fn original_set_compute_root_signature = nullptr;
inline set_compute_root_descriptor_table_fn original_set_compute_root_descriptor_table = nullptr;
inline set_compute_root_constant_fn original_set_compute_root_constant = nullptr;
inline set_compute_root_constants_fn original_set_compute_root_constants = nullptr;
inline set_compute_root_view_fn original_set_compute_root_cbv = nullptr;
inline set_compute_root_view_fn original_set_compute_root_srv = nullptr;
inline set_compute_root_view_fn original_set_compute_root_uav = nullptr;
inline set_compute_root_signature_fn original_set_graphics_root_signature = nullptr;
inline set_compute_root_descriptor_table_fn original_set_graphics_root_descriptor_table = nullptr;
inline set_compute_root_constant_fn original_set_graphics_root_constant = nullptr;
inline set_compute_root_constants_fn original_set_graphics_root_constants = nullptr;
inline set_compute_root_view_fn original_set_graphics_root_cbv = nullptr;
inline set_compute_root_view_fn original_set_graphics_root_srv = nullptr;
inline set_compute_root_view_fn original_set_graphics_root_uav = nullptr;
inline draw_instanced_fn original_draw_instanced = nullptr;
inline draw_indexed_instanced_fn original_draw_indexed_instanced = nullptr;
inline set_render_targets_fn original_set_render_targets = nullptr;
inline clear_render_target_view_fn original_clear_render_target_view = nullptr;
inline clear_depth_stencil_view_fn original_clear_depth_stencil_view = nullptr;
inline dispatch_fn original_dispatch = nullptr;
inline execute_indirect_fn original_execute_indirect = nullptr;
inline dispatch_rays_fn original_dispatch_rays = nullptr;
inline copy_buffer_region_fn original_copy_buffer_region = nullptr;
inline copy_texture_region_fn original_copy_texture_region = nullptr;
inline copy_resource_fn original_copy_resource = nullptr;
inline resolve_subresource_fn original_resolve_subresource = nullptr;
inline resource_barrier_fn original_resource_barrier = nullptr;
inline clear_uav_uint_fn original_clear_uav_uint = nullptr;
inline clear_uav_float_fn original_clear_uav_float = nullptr;
inline marker_fn original_set_marker = nullptr;
inline marker_fn original_begin_event = nullptr;
inline end_event_fn original_end_event = nullptr;
inline meta_command_fn original_initialize_meta_command = nullptr;
inline meta_command_fn original_execute_meta_command = nullptr;
inline execute_command_lists_fn original_execute_command_lists = nullptr;
inline queue_signal_fn original_queue_signal = nullptr;
inline present_fn original_present = nullptr;
inline create_graphics_pipeline_state_fn original_create_graphics_pipeline_state = nullptr;
inline create_compute_pipeline_state_fn original_create_compute_pipeline_state = nullptr;
inline create_descriptor_heap_fn original_create_descriptor_heap = nullptr;
inline create_root_signature_fn original_create_root_signature = nullptr;
inline create_constant_buffer_view_fn original_create_constant_buffer_view = nullptr;
inline create_shader_resource_view_fn original_create_shader_resource_view = nullptr;
inline create_unordered_access_view_fn original_create_unordered_access_view = nullptr;
inline create_render_target_view_fn original_create_render_target_view = nullptr;
inline create_depth_stencil_view_fn original_create_depth_stencil_view = nullptr;
inline copy_descriptors_fn original_copy_descriptors = nullptr;
inline copy_descriptors_simple_fn original_copy_descriptors_simple = nullptr;

template <typename Function>
bool patch_vtable_slot(void **vtable, std::size_t index, void *replacement, Function &original) noexcept
{
    void **slot = vtable + index;
    DWORD old_protection = 0;
    if (!VirtualProtect(slot, sizeof(void *), PAGE_READWRITE, &old_protection))
        return false;

    void *current = *slot;
    bool compatible = current == replacement;
    if (current != replacement)
    {
        if (original != nullptr && current != reinterpret_cast<void *>(original))
        {
            compatible = false;
        }
        else
        {
            if (original == nullptr)
                original = reinterpret_cast<Function>(current);
            InterlockedExchangePointer(slot, replacement);
            compatible = true;
        }
    }

    DWORD ignored = 0;
    const bool restored = VirtualProtect(slot, sizeof(void *), old_protection, &ignored) != FALSE;
    FlushInstructionCache(GetCurrentProcess(), slot, sizeof(void *));
    return compatible && restored;
}
} // namespace twinmeleon
