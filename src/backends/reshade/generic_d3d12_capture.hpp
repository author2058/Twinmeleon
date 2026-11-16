#pragma once

#include "../../discovery/d3d12_action_recorder.hpp"
#include "../../compositor/d3d11_pair_renderer.hpp"
#include "generated_preset_workflow.hpp"

#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>

namespace twinmeleon
{
// The ReShade host owns presentation; the shared D3D12 recorder owns discovery,
// matching and composition at the selected effect boundary.
class generic_d3d12_capture
{
public:
    ~generic_d3d12_capture();
    bool start(const std::wstring &preset_path, std::string &status,
        bool load_default_preset = true, bool descriptor_content = true);
    bool set_observation_enabled(bool enabled) noexcept;
    bool quiesce_runtime_gpu(std::uint32_t timeout_milliseconds) noexcept;
    bool request_discovery_capture(discovery_capture_label label) noexcept;
    void poll_discovery(bool auto_preview = true);
    bool begin_generation();
    bool generation_running() const noexcept { return workflow_.generation_running(); }
    const preset_generation_result &generated() const noexcept { return workflow_.generated(); }
    bool preview_generated(std::size_t index);
    std::size_t preview_index() const noexcept { return workflow_.preview_index(); }
    bool preview_ready() const noexcept
    {
        return workflow_.preview_ready(recorder_.runtime_status().completed_pairs);
    }
    const std::string &preview_failures() const noexcept { return workflow_.preview_failures(); }
    bool save_generated(const std::wstring &path, std::wstring &saved_path);
    bool import_preset(const std::wstring &path);
    const std::string &workflow_status() const noexcept { return workflow_.status(); }
    bool workflow_warning() const noexcept { return workflow_.status_warning(); }
    discovery_capture_status discovery_status() const noexcept
    {
        return recorder_.status();
    }
    bool prepare(ID3D11Device *device, ID3D11Texture2D *back_buffer);
    bool acquire(d3d11_composition_pair &pair);
    void set_composition(display_mode mode, float wipe_position, bool divider,
        bool writeback_enabled = true, float crop_position = 0.5F) noexcept;
    void set_stabilization_mode(temporal_jitter_compensation_mode mode) noexcept
    {
        recorder_.set_runtime_stabilization_mode(mode);
    }
    const std::string &status() const noexcept { return status_; }
    bool calibrate_jitter() { return recorder_.calibrate_jitter(); }
    void set_jitter_enabled(bool value) { recorder_.set_jitter_enabled(value); }
    std::string jitter_status() { return recorder_.jitter_status(); }
    std::string jitter_diagnostics() { return recorder_.jitter_diagnostics(); }
    bool jitter_calibrating() { return recorder_.jitter_calibrating(); }
    DXGI_FORMAT format() const noexcept { return format_; }
    std::uint64_t generation() const noexcept { return generation_; }
    d3d12_runtime_match_status match_status() const noexcept { return recorder_.runtime_status(); }
    d3d12_runtime_candidate_snapshot candidates() const noexcept
    {
        return recorder_.runtime_candidates();
    }
    bool select_candidate(std::uint32_t index) noexcept
    {
        return recorder_.select_runtime_candidate(index);
    }
    bool select_occurrence(std::uint32_t index) noexcept
    {
        return recorder_.select_runtime_occurrence(index);
    }

private:
    d3d12_action_recorder recorder_;
    generated_preset_workflow workflow_;
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> a_texture_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> b_texture_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> a_view_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> b_view_;
    HANDLE a_handle_ = nullptr;
    HANDLE b_handle_ = nullptr;
    DXGI_FORMAT format_ = DXGI_FORMAT_UNKNOWN;
    std::uint32_t width_ = 0;
    std::uint32_t height_ = 0;
    std::uint64_t generation_ = 0;
    bool surface_reconfiguration_failed_ = false;
    bool started_ = false;
    std::string status_;
    std::wstring output_directory_;
};
} // namespace twinmeleon
