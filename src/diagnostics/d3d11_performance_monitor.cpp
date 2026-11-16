#include "d3d11_performance_monitor.hpp"

#include <algorithm>

namespace
{
double elapsed_ms(std::uint64_t begin, std::uint64_t end, std::uint64_t frequency)
{
    if (end < begin || frequency == 0)
        return 0.0;
    return static_cast<double>(end - begin) * 1000.0 / static_cast<double>(frequency);
}
} // namespace

namespace twinmeleon
{
bool d3d11_performance_monitor::initialize(ID3D11Device *device)
{
    reset();
    if (device == nullptr)
        return false;

    D3D11_QUERY_DESC query_desc = {};
    query_desc.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
    if (FAILED(device->CreateQuery(&query_desc, &disjoint_query_)))
    {
        reset();
        return false;
    }

    query_desc.Query = D3D11_QUERY_TIMESTAMP;
    for (auto &query : timestamp_queries_)
    {
        if (FAILED(device->CreateQuery(&query_desc, &query)))
        {
            reset();
            return false;
        }
    }

    Microsoft::WRL::ComPtr<IDXGIDevice> dxgi_device;
    Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
    if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgi_device))) &&
        SUCCEEDED(dxgi_device->GetAdapter(&adapter)))
    {
        adapter.As(&adapter_);
        query_local_vram(baseline_local_vram_bytes_);
    }

    return true;
}

void d3d11_performance_monitor::reset() noexcept
{
    state_ = sample_state::idle;
    sample_valid_ = false;
    sampled_frame_id_ = 0;
    baseline_local_vram_bytes_ = 0;
    adapter_.Reset();
    for (auto &query : timestamp_queries_)
        query.Reset();
    disjoint_query_.Reset();
}

bool d3d11_performance_monitor::begin_frame(ID3D11DeviceContext *context, std::uint64_t frame_id)
{
    if (context == nullptr || disjoint_query_ == nullptr || state_ != sample_state::idle ||
        frame_id < warmup_frames || frame_id % sample_interval_frames != 0)
        return false;

    sampled_frame_id_ = frame_id;
    sample_valid_ = true;
    state_ = sample_state::recording;
    context->Begin(disjoint_query_.Get());
    return true;
}

void d3d11_performance_monitor::before_copy_a(ID3D11DeviceContext *context)
{
    write_timestamp(context, 0);
}

void d3d11_performance_monitor::after_copy_a(ID3D11DeviceContext *context)
{
    write_timestamp(context, 1);
}

void d3d11_performance_monitor::before_copy_b(ID3D11DeviceContext *context)
{
    write_timestamp(context, 2);
}

void d3d11_performance_monitor::after_copy_b(ID3D11DeviceContext *context)
{
    write_timestamp(context, 3);
}

void d3d11_performance_monitor::before_capture_compositor(ID3D11DeviceContext *context)
{
    write_timestamp(context, 4);
}

void d3d11_performance_monitor::after_capture_compositor(ID3D11DeviceContext *context)
{
    write_timestamp(context, 5);
}

void d3d11_performance_monitor::after_display_compositor(ID3D11DeviceContext *context)
{
    write_timestamp(context, 6);
}

void d3d11_performance_monitor::after_overlay_compositor(ID3D11DeviceContext *context)
{
    write_timestamp(context, 7);
}

void d3d11_performance_monitor::after_spout(ID3D11DeviceContext *context)
{
    write_timestamp(context, 8);
}

void d3d11_performance_monitor::end_frame(ID3D11DeviceContext *context, bool valid)
{
    if (context == nullptr || state_ != sample_state::recording)
        return;

    sample_valid_ = sample_valid_ && valid;
    context->End(disjoint_query_.Get());
    state_ = sample_state::pending;
}

bool d3d11_performance_monitor::try_collect(
    ID3D11DeviceContext *context,
    d3d11_performance_sample &sample)
{
    sample = {};
    if (context == nullptr || state_ != sample_state::pending)
        return false;

    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint = {};
    const HRESULT disjoint_result = context->GetData(
        disjoint_query_.Get(),
        &disjoint,
        sizeof(disjoint),
        D3D11_ASYNC_GETDATA_DONOTFLUSH);
    if (disjoint_result == S_FALSE)
        return false;
    if (FAILED(disjoint_result))
    {
        state_ = sample_state::idle;
        return false;
    }
    if (!sample_valid_)
    {
        state_ = sample_state::idle;
        return false;
    }

    std::array<std::uint64_t, timestamp_count> timestamps = {};
    for (std::size_t index = 0; index < timestamp_count; ++index)
    {
        const HRESULT timestamp_result = context->GetData(
            timestamp_queries_[index].Get(),
            &timestamps[index],
            sizeof(timestamps[index]),
            D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if (timestamp_result == S_FALSE)
            return false;
        if (FAILED(timestamp_result))
        {
            state_ = sample_state::idle;
            return false;
        }
    }

    state_ = sample_state::idle;
    if (!sample_valid_ || disjoint.Disjoint || disjoint.Frequency == 0)
        return false;

    sample.frame_id = sampled_frame_id_;
    sample.copy_a_ms = elapsed_ms(timestamps[0], timestamps[1], disjoint.Frequency);
    sample.copy_b_ms = elapsed_ms(timestamps[2], timestamps[3], disjoint.Frequency);
    sample.capture_compositor_ms = elapsed_ms(timestamps[4], timestamps[5], disjoint.Frequency);
    sample.display_compositor_ms = elapsed_ms(timestamps[5], timestamps[6], disjoint.Frequency);
    sample.overlay_compositor_ms = elapsed_ms(timestamps[6], timestamps[7], disjoint.Frequency);
    sample.spout_ms = elapsed_ms(timestamps[7], timestamps[8], disjoint.Frequency);
    sample.added_gpu_work_ms = sample.copy_a_ms + sample.copy_b_ms +
        sample.capture_compositor_ms + sample.display_compositor_ms + sample.overlay_compositor_ms + sample.spout_ms;

    query_local_vram(sample.local_vram_usage_bytes);
    sample.local_vram_change_since_runtime_init_bytes = static_cast<std::int64_t>(sample.local_vram_usage_bytes) -
        static_cast<std::int64_t>(baseline_local_vram_bytes_);
    return true;
}

void d3d11_performance_monitor::write_timestamp(ID3D11DeviceContext *context, std::size_t index)
{
    if (context != nullptr && state_ == sample_state::recording && index < timestamp_queries_.size())
        context->End(timestamp_queries_[index].Get());
}

bool d3d11_performance_monitor::query_local_vram(std::uint64_t &usage_bytes) const noexcept
{
    usage_bytes = 0;
    if (adapter_ == nullptr)
        return false;

    DXGI_QUERY_VIDEO_MEMORY_INFO info = {};
    if (FAILED(adapter_->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)))
        return false;

    usage_bytes = info.CurrentUsage;
    return true;
}
} // namespace twinmeleon
