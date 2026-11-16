#pragma once

#include <d3d11.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>

namespace twinmeleon
{
struct d3d11_performance_sample
{
    std::uint64_t frame_id = 0;
    double copy_a_ms = 0.0;
    double copy_b_ms = 0.0;
    double capture_compositor_ms = 0.0;
    double display_compositor_ms = 0.0;
    double overlay_compositor_ms = 0.0;
    double spout_ms = 0.0;
    double added_gpu_work_ms = 0.0;
    std::uint64_t local_vram_usage_bytes = 0;
    std::int64_t local_vram_change_since_runtime_init_bytes = 0;
};

class d3d11_performance_monitor
{
public:
    bool initialize(ID3D11Device *device);
    void reset() noexcept;

    bool begin_frame(ID3D11DeviceContext *context, std::uint64_t frame_id);
    void before_copy_a(ID3D11DeviceContext *context);
    void after_copy_a(ID3D11DeviceContext *context);
    void before_copy_b(ID3D11DeviceContext *context);
    void after_copy_b(ID3D11DeviceContext *context);
    void before_capture_compositor(ID3D11DeviceContext *context);
    void after_capture_compositor(ID3D11DeviceContext *context);
    void after_display_compositor(ID3D11DeviceContext *context);
    void after_overlay_compositor(ID3D11DeviceContext *context);
    void after_spout(ID3D11DeviceContext *context);
    void end_frame(ID3D11DeviceContext *context, bool valid = true);

    bool try_collect(ID3D11DeviceContext *context, d3d11_performance_sample &sample);

private:
    enum class sample_state
    {
        idle,
        recording,
        pending,
    };

    static constexpr std::uint64_t warmup_frames = 300;
    static constexpr std::uint64_t sample_interval_frames = 60;
    static constexpr std::size_t timestamp_count = 9;

    void write_timestamp(ID3D11DeviceContext *context, std::size_t index);
    bool query_local_vram(std::uint64_t &usage_bytes) const noexcept;

    Microsoft::WRL::ComPtr<ID3D11Query> disjoint_query_;
    std::array<Microsoft::WRL::ComPtr<ID3D11Query>, timestamp_count> timestamp_queries_;
    Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter_;
    std::uint64_t baseline_local_vram_bytes_ = 0;
    std::uint64_t sampled_frame_id_ = 0;
    sample_state state_ = sample_state::idle;
    bool sample_valid_ = false;
};
} // namespace twinmeleon
