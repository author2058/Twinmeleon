#include "d3d12_action_recorder.hpp"
#include "d3d12_action_recorder_internal.hpp"
#include "d3d12_action_hook_state.hpp"

#include <Windows.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <algorithm>
#include <new>
#include <system_error>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

namespace twinmeleon
{
thread_local ID3D12GraphicsCommandList *sweep_recording_list_on_thread = nullptr;
d3d12_observer_initialization_result d3d12_action_recorder::initialize_generic_observer(bool descriptor_content) noexcept
{
    d3d12_observer_initialization_result result;
    std::scoped_lock lock(mutex_);
    if (hooked_device_vtable_ != nullptr && hooked_vtable_ != nullptr && hooked_queue_vtable_ != nullptr &&
        hooked_swap_chain_vtable_ != nullptr)
    {
        result.initialized = true;
        return result;
    }

    descriptor_content_enabled_.store(descriptor_content,std::memory_order_release);
    const scoped_generic_observer_probe mark_internal_probe;

    ComPtr<IDXGIFactory1> factory;
    result.hresult = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
    if (FAILED(result.hresult) || factory == nullptr)
    {
        result.failed_stage = d3d12_observer_initialization_stage::create_factory;
        return result;
    }

    ComPtr<ID3D12Device> device;
    for (UINT adapter_index = 0;; ++adapter_index)
    {
        ComPtr<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(adapter_index, &adapter) == DXGI_ERROR_NOT_FOUND)
            break;

        DXGI_ADAPTER_DESC1 desc = {};
        if (FAILED(adapter->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0)
            continue;

        result.hresult = D3D12CreateDevice(
            adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device));
        if (SUCCEEDED(result.hresult) && device != nullptr)
            break;
        device.Reset();
    }
    if (device == nullptr)
    {
        result.failed_stage = d3d12_observer_initialization_stage::create_device;
        return result;
    }
    D3D12_COMMAND_QUEUE_DESC queue_desc = {};
    queue_desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    queue_desc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
    queue_desc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
    ComPtr<ID3D12CommandQueue> command_queue;
    result.hresult = device->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&command_queue));
    if (FAILED(result.hresult) || command_queue == nullptr)
    {
        result.failed_stage = d3d12_observer_initialization_stage::create_command_queue;
        return result;
    }

    ComPtr<ID3D12CommandAllocator> allocator;
    result.hresult = device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator));
    if (FAILED(result.hresult) || allocator == nullptr)
    {
        result.failed_stage = d3d12_observer_initialization_stage::create_allocator;
        return result;
    }

    ComPtr<ID3D12GraphicsCommandList> command_list;
    result.hresult = device->CreateCommandList(
        0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&command_list));
    if (FAILED(result.hresult) ||
        command_list == nullptr)
    {
        result.failed_stage = d3d12_observer_initialization_stage::create_command_list;
        return result;
    }

    ComPtr<IDXGIFactory2> factory2;
    result.hresult = factory.As(&factory2);
    if (FAILED(result.hresult) || factory2 == nullptr)
    {
        result.failed_stage = d3d12_observer_initialization_stage::create_swap_chain;
        return result;
    }
    DXGI_SWAP_CHAIN_DESC1 swap_chain_desc = {};
    swap_chain_desc.Width = 1;
    swap_chain_desc.Height = 1;
    swap_chain_desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    swap_chain_desc.SampleDesc.Count = 1;
    swap_chain_desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swap_chain_desc.BufferCount = 2;
    swap_chain_desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    ComPtr<IDXGISwapChain1> swap_chain;
    result.hresult = factory2->CreateSwapChainForComposition(
        command_queue.Get(), &swap_chain_desc, nullptr, &swap_chain);
    if (FAILED(result.hresult) || swap_chain == nullptr)
    {
        result.failed_stage = d3d12_observer_initialization_stage::create_swap_chain;
        return result;
    }

    // Close the empty bootstrap list before replacing its vtable. When this
    // observer is initialized from a ReShade add-on, the probe interface may
    // itself be a ReShade wrapper. Calling the saved wrapper Close through our
    // freshly installed hook re-enters ReShade while hook installation is
    // still in progress and terminates the host process.
    result.hresult = command_list->Close();
    if (FAILED(result.hresult))
    {
        result.failed_stage = d3d12_observer_initialization_stage::close_probe_list;
        return result;
    }

    const bool device_hooks = install_device_hooks(device.Get());
    const bool command_hooks = install_hooks(command_list.Get());
    const bool queue_hooks = install_queue_hooks(command_queue.Get());
    const bool swap_chain_hooks = install_swap_chain_hooks(swap_chain.Get());
    if (!device_hooks || !command_hooks || !queue_hooks || !swap_chain_hooks)
    {
        result.failed_stage = d3d12_observer_initialization_stage::install_hooks;
        result.hresult = E_FAIL;
        return result;
    }
    result.initialized = true;
    result.failed_stage = d3d12_observer_initialization_stage::none;
    return result;
}


bool d3d12_action_recorder::request_capture(discovery_capture_label label) noexcept
{
    if (!observation_enabled_.load(std::memory_order_acquire))
        return false;
    std::scoped_lock lock(mutex_, descriptor_mutex_);
    const discovery_capture_state current = state_.load(std::memory_order_relaxed);
    if (effect_capture_busy(current))
        return false;
    if (sweep_batch_mode_ || sweep_written_lists_ != sweep_submitted_lists_)
        return false;

    label_ = label;
    failure_ = discovery_capture_failure::none;
    frame_id_ = 0;
    action_count_ = 0;
    capture_compute_root_signature_ = nullptr;
    capture_graphics_root_signature_ = nullptr;
    descriptor_probe_count_ = 0;
    descriptor_probe_overflow_ = false;
    resource_count_ = 0;
    sweep_resource_count_ = 0;
    pipeline_count_ = 0;
    meta_command_count_ = 0;
    active_command_list_.store(nullptr, std::memory_order_release);
    active_command_list4_.store(nullptr, std::memory_order_release);
    closed_command_list_ = nullptr;
    close_result_ = S_OK;
    submitted_queue_.Reset();
    completion_fence_.Reset();
    completion_value_ = 0;
    generic_sweep_active_ = false;
    generic_sweep_incomplete_list_skips_ = 0;
    sweep_batch_mode_ = false;
    sweep_collecting_done_ = false;
    generic_sweep_waiting_for_present_ = false;
    generic_sweep_frame_open_ = false;
    for (auto &entry : sweep_active_lists_)
        entry.reset();
    for (auto &entry : sweep_closed_lists_)
        entry.reset();
    state_.store(discovery_capture_state::armed, std::memory_order_release);
    return true;
}

bool d3d12_action_recorder::request_capture_sweep(discovery_capture_label label) noexcept
{
    if (!observation_enabled_.load(std::memory_order_acquire))
        return false;
    std::scoped_lock lock(mutex_, descriptor_mutex_);
    const discovery_capture_state current = state_.load(std::memory_order_relaxed);
    if (effect_capture_busy(current))
        return false;
    if (sweep_batch_mode_ || sweep_written_lists_ != sweep_submitted_lists_)
        return false;

    if (!sweep_writer_thread_.joinable())
    {
        try
        {
            sweep_writer_thread_ = std::thread([this] { sweep_writer_loop(); });
        }
        catch (const std::system_error &)
        {
            failure_ = discovery_capture_failure::output_write;
            state_.store(discovery_capture_state::failed, std::memory_order_release);
            return false;
        }
    }

    label_ = label;
    failure_ = discovery_capture_failure::none;
    frame_id_ = 0;
    action_count_ = 0;
    capture_compute_root_signature_ = nullptr;
    capture_graphics_root_signature_ = nullptr;
    descriptor_probe_count_ = 0;
    descriptor_probe_overflow_ = false;
    resource_count_ = 0;
    sweep_resource_count_ = 0;
    pipeline_count_ = 0;
    meta_command_count_ = 0;
    active_command_list_.store(nullptr, std::memory_order_release);
    active_command_list4_.store(nullptr, std::memory_order_release);
    closed_command_list_ = nullptr;
    close_result_ = S_OK;
    submitted_queue_.Reset();
    completion_fence_.Reset();
    completion_value_ = 0;
    generic_sweep_active_ = true;
    generic_sweep_incomplete_list_skips_ = 0;
    sweep_batch_mode_ = true;
    sweep_collecting_done_ = false;
    sweep_drain_presents_remaining_ = 0;
    sweep_recorded_lists_ = 0;
    sweep_submitted_lists_ = 0;
    sweep_written_lists_ = 0;
    generic_sweep_waiting_for_present_ = true;
    generic_sweep_frame_open_ = false;
    generic_sweep_id_ = GetTickCount64();
    if (generic_sweep_id_ == 0)
        generic_sweep_id_ = 1;
    generic_sweep_target_ordinal_ = 0;
    generic_sweep_seen_resets_ = 0;
    generic_sweep_repetition_ = 0;
    generic_sweep_terminal_target_ordinal_ = 0;
    generic_sweep_terminal_seen_resets_ = 0;
    captured_sweep_ordinal_ = 0;
    captured_sweep_repetition_ = 0;
    for (auto &entry : sweep_active_lists_)
        entry.reset();
    for (auto &entry : sweep_closed_lists_)
        entry.reset();
    state_.store(discovery_capture_state::recording, std::memory_order_release);
    return true;
}

bool d3d12_action_recorder::begin_frame(
    ID3D12Device *,
    ID3D12GraphicsCommandList *command_list,
    std::uint64_t frame_id) noexcept
{
    if (command_list == nullptr || frame_id == 0 ||
        state_.load(std::memory_order_acquire) != discovery_capture_state::armed)
    {
        return false;
    }

    std::scoped_lock lock(mutex_);
    if (state_.load(std::memory_order_relaxed) != discovery_capture_state::armed)
        return false;
    if (!install_hooks(command_list))
    {
        fail_recording(discovery_capture_failure::hook_installation);
        return false;
    }

    frame_id_ = frame_id;
    oracle_anchor_ = true;
    action_count_ = 0;
    capture_compute_root_signature_ = nullptr;
    capture_graphics_root_signature_ = nullptr;
    descriptor_probe_count_ = 0;
    descriptor_probe_overflow_ = false;
    resource_count_ = 0;
    sweep_resource_count_ = 0;
    pipeline_count_ = 0;
    meta_command_count_ = 0;
    closed_command_list_ = nullptr;
    close_result_ = S_OK;
    submitted_queue_.Reset();
    completion_fence_.Reset();
    completion_value_ = 0;
    generic_sweep_active_ = false;
    generic_sweep_incomplete_list_skips_ = 0;
    generic_sweep_waiting_for_present_ = false;
    generic_sweep_frame_open_ = false;
    active_command_list_.store(command_list, std::memory_order_release);
    state_.store(discovery_capture_state::recording, std::memory_order_release);
    return true;
}

void d3d12_action_recorder::begin_command_list_from_reset(
    ID3D12GraphicsCommandList *command_list,
    ID3D12PipelineState *initial_state) noexcept
{
    if (command_list == nullptr)
        return;

    std::scoped_lock lock(mutex_);
    runtime_compositor_.discard_recording(command_list);
    runtime_jitter_source_.discard_recording(command_list);
    if (runtime_state_.load(std::memory_order_relaxed) != d3d12_runtime_match_state::disabled)
        ++runtime_observed_resets_;
    if (runtime_state_.load(std::memory_order_relaxed) ==
        d3d12_runtime_match_state::selecting_bundle)
    {
        runtime_bundle_selector_.finish_command_list(
            reinterpret_cast<std::uintptr_t>(command_list), false);
    }
    clear_runtime_lookback_locked(command_list);
    clear_runtime_command_state_locked(command_list);
    if (runtime_state_.load(std::memory_order_relaxed) != d3d12_runtime_match_state::disabled)
    {
        if (runtime_command_restore_state *state =
                runtime_restore_state_locked(command_list, true);
            state != nullptr)
        {
            state->pipeline_state = initial_state;
        }
    }
    if (runtime_command_list_.load(std::memory_order_relaxed) == command_list &&
        (runtime_state_.load(std::memory_order_relaxed) == d3d12_runtime_match_state::matching ||
         runtime_state_.load(std::memory_order_relaxed) ==
             d3d12_runtime_match_state::matched_waiting_for_close))
    {
        runtime_command_list_.store(nullptr, std::memory_order_release);
        runtime_a_source_.Reset();
        runtime_b_source_.Reset();
        runtime_matcher_.reset();
        runtime_state_.store(d3d12_runtime_match_state::seeking, std::memory_order_release);
    }

    if (sweep_batch_mode_)
    {
        if (sweep_collecting_done_ || generic_sweep_waiting_for_present_ ||
            !generic_sweep_frame_open_ ||
            state_.load(std::memory_order_relaxed) != discovery_capture_state::recording ||
            hooked_vtable_ != *reinterpret_cast<void ***>(command_list))
            return;
        if (generic_sweep_seen_resets_ >= generic_sweep_maximum_command_lists)
        {
            fail_recording(discovery_capture_failure::action_capacity);
            return;
        }
        // Reset may discard a closed list without ever submitting it.  It is
        // not part of the executed frame and must not be mistaken for a later
        // submission of the same COM object.
        for (auto &entry : sweep_closed_lists_)
        {
            if (entry != nullptr && entry->command_list == command_list)
            {
                ++generic_sweep_incomplete_list_skips_;
                --sweep_recorded_lists_;
                entry.reset();
            }
        }
        for (const auto &entry : sweep_active_lists_)
        {
            if (entry != nullptr && entry->command_list == command_list)
            {
                ++generic_sweep_incomplete_list_skips_;
                fail_recording(discovery_capture_failure::synchronization);
                return;
            }
        }
        for (std::size_t slot_index = 0; slot_index < sweep_active_lists_.size(); ++slot_index)
        {
            auto &slot = sweep_active_lists_[slot_index];
            if (slot != nullptr || sweep_closed_lists_[slot_index] != nullptr)
                continue;
            std::unique_ptr<sweep_list_record> record(new (std::nothrow) sweep_list_record());
            if (record == nullptr)
            {
                fail_recording(discovery_capture_failure::action_capacity);
                return;
            }
            record->command_list = command_list;
            record->sweep_id = generic_sweep_id_;
            record->frame_ordinal = generic_sweep_repetition_;
            record->list_ordinal = generic_sweep_seen_resets_++;
            ++generic_capture_sequence_;
            if (generic_capture_sequence_ == 0)
                ++generic_capture_sequence_;
            record->frame_id = generic_capture_sequence_;
            slot = std::move(record);
            ++sweep_recorded_lists_;
            generic_sweep_target_ordinal_ = generic_sweep_seen_resets_;
            return;
        }
        fail_recording(discovery_capture_failure::action_capacity);
        return;
    }

    if (state_.load(std::memory_order_relaxed) != discovery_capture_state::armed ||
        hooked_vtable_ != *reinterpret_cast<void ***>(command_list))
    {
        return;
    }

    if (generic_sweep_active_)
    {
        if (generic_sweep_waiting_for_present_ || !generic_sweep_frame_open_)
            return;
        const std::uint32_t ordinal = generic_sweep_seen_resets_++;
        if (ordinal != generic_sweep_target_ordinal_)
            return;
        captured_sweep_ordinal_ = ordinal;
        captured_sweep_repetition_ = generic_sweep_repetition_;
    }

    ++generic_capture_sequence_;
    if (generic_capture_sequence_ == 0)
        ++generic_capture_sequence_;
    frame_id_ = generic_capture_sequence_;
    oracle_anchor_ = false;
    action_count_ = 0;
    capture_compute_root_signature_ = nullptr;
    capture_graphics_root_signature_ = nullptr;
    descriptor_probe_count_ = 0;
    descriptor_probe_overflow_ = false;
    resource_count_ = 0;
    sweep_resource_count_ = 0;
    pipeline_count_ = 0;
    meta_command_count_ = 0;
    closed_command_list_ = nullptr;
    close_result_ = S_OK;
    submitted_queue_.Reset();
    completion_fence_.Reset();
    completion_value_ = 0;
    active_command_list_.store(command_list, std::memory_order_release);
    state_.store(discovery_capture_state::recording, std::memory_order_release);
}

void d3d12_action_recorder::reset() noexcept
{
    std::scoped_lock lock(mutex_);
    reset_runtime_match_locked(true);
    active_command_list_.store(nullptr, std::memory_order_release);
    active_command_list4_.store(nullptr, std::memory_order_release);
    closed_command_list_ = nullptr;
    close_result_ = S_OK;
    submitted_queue_.Reset();
    completion_fence_.Reset();
    completion_value_ = 0;
    generic_sweep_active_ = false;
    sweep_batch_mode_ = false;
    sweep_collecting_done_ = false;
    generic_sweep_waiting_for_present_ = false;
    generic_sweep_frame_open_ = false;
    for (auto &entry : sweep_active_lists_)
        entry.reset();
    for (auto &entry : sweep_closed_lists_)
        entry.reset();
    state_.store(discovery_capture_state::idle, std::memory_order_release);
    failure_ = discovery_capture_failure::none;
    frame_id_ = 0;
    action_count_ = 0;
    capture_compute_root_signature_ = nullptr;
    capture_graphics_root_signature_ = nullptr;
    descriptor_probe_count_ = 0;
    descriptor_probe_overflow_ = false;
    resource_count_ = 0;
    pipeline_count_ = 0;
}

void d3d12_action_recorder::observe_command_list_clear_state(
    ID3D12GraphicsCommandList *command_list,
    ID3D12PipelineState *initial_state) noexcept
{
    if (command_list == nullptr)
        return;

    std::scoped_lock lock(mutex_);
    if (runtime_state_.load(std::memory_order_relaxed) == d3d12_runtime_match_state::disabled)
        return;

    ++runtime_observed_clear_states_;
    clear_runtime_command_state_locked(command_list);
    if (runtime_command_restore_state *state = runtime_restore_state_locked(command_list, true);
        state != nullptr)
    {
        state->pipeline_state = initial_state;
        state->compute_root_state_restorable = false;
    }
}

discovery_capture_status d3d12_action_recorder::status() const noexcept
{
    std::scoped_lock lock(mutex_);
    discovery_capture_status result;
    result.state = state_.load(std::memory_order_relaxed);
    result.label = label_;
    result.failure = failure_;
    result.sweep_id = generic_sweep_id_;
    result.action_count = static_cast<std::uint32_t>(action_count_);
    result.sweep_active = generic_sweep_active_;
    result.sweep_command_list_ordinal = generic_sweep_target_ordinal_;
    result.sweep_repetition = std::min(generic_sweep_repetition_, generic_sweep_repetitions - 1);
    result.sweep_repetition_count = generic_sweep_repetitions;
    result.sweep_seen_resets = generic_sweep_seen_resets_;
    result.sweep_terminal_target_ordinal = generic_sweep_terminal_target_ordinal_;
    result.sweep_terminal_seen_resets = generic_sweep_terminal_seen_resets_;
    result.sweep_waiting_for_present = generic_sweep_waiting_for_present_;
    result.sweep_frame_open = generic_sweep_frame_open_;
    result.dxgi_present_calls = generic_dxgi_present_calls_;
    result.sweep_incomplete_list_skips = generic_sweep_incomplete_list_skips_;
    result.sweep_recorded_lists = sweep_recorded_lists_;
    result.sweep_submitted_lists = sweep_submitted_lists_;
    result.sweep_written_lists = sweep_written_lists_;
    result.active_list = active_command_list_.load(std::memory_order_relaxed) != nullptr;
    result.closed_list = closed_command_list_ != nullptr;
    result.submitted_queue = submitted_queue_ != nullptr;
    result.completion_fence = completion_fence_ != nullptr;
    return result;
}

bool d3d12_action_recorder::is_recording(ID3D12GraphicsCommandList *command_list) const noexcept
{
    if (state_.load(std::memory_order_acquire) != discovery_capture_state::recording)
        return false;
    if (sweep_batch_mode_)
    {
        std::scoped_lock lock(mutex_);
        for (const auto &entry : sweep_active_lists_)
        {
            if (entry != nullptr && entry->command_list == command_list)
            {
                sweep_recording_list_on_thread = command_list;
                return true;
            }
        }
        return false;
    }
    return active_command_list_.load(std::memory_order_acquire) == command_list;
}

bool d3d12_action_recorder::is_recording_interface(const void *command_list) const noexcept
{
    if (sweep_batch_mode_ && command_list != nullptr)
    {
        auto *interface_pointer = static_cast<IUnknown *>(const_cast<void *>(command_list));
        ComPtr<ID3D12GraphicsCommandList> base;
        if (SUCCEEDED(interface_pointer->QueryInterface(IID_PPV_ARGS(&base))) && base != nullptr)
            return is_recording(base.Get());
        return false;
    }
    return state_.load(std::memory_order_acquire) == discovery_capture_state::recording &&
        (active_command_list_.load(std::memory_order_acquire) == command_list ||
         active_command_list4_.load(std::memory_order_acquire) == command_list);
}

bool d3d12_action_recorder::needs_descriptor_observation() const noexcept
{
    // G3 has its own authoritative contents. A legacy consumer claims this
    // cache once, then keeps it current even while its commands are paused.
    return hooked_device_vtable_ != nullptr && descriptor_content_enabled_.load(std::memory_order_acquire);
}

bool d3d12_action_recorder::needs_render_target_descriptor_observation() const noexcept
{
    // RTV/DSV slots follow the same lifetime rule as shader-visible descriptors.
    return needs_descriptor_observation();
}

bool d3d12_action_recorder::needs_close_observation(
    ID3D12GraphicsCommandList *command_list) const noexcept
{
    if (!observation_enabled_.load(std::memory_order_acquire))
        return false;
    if (is_recording(command_list))
        return true;
    const d3d12_runtime_match_state state = runtime_state_.load(std::memory_order_acquire);
    if (state == d3d12_runtime_match_state::selecting_bundle)
        return true;
    if (runtime_occurrence_command_list_.load(std::memory_order_acquire) == command_list)
        return true;
    return (state == d3d12_runtime_match_state::matching ||
            state == d3d12_runtime_match_state::matched_waiting_for_close) &&
        runtime_command_list_.load(std::memory_order_acquire) == command_list;
}

} // namespace twinmeleon
