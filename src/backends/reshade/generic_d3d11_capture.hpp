#pragma once

#include "../../discovery/d3d11_action_probe.hpp"
#include "generated_preset_workflow.hpp"
#include "../../compositor/d3d11_pair_renderer.hpp"
#include "../../compositor/d3d11_temporal_alignment.hpp"
#include "../../compositor/d3d11_jitter_source.hpp"

#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>

namespace twinmeleon
{
// Uses the same D3D11 preset matcher as the independent host. ReShade's
// low-level command events supply D3D11 actions without choosing ReShade
// effect times. The GPU copy/executor stays API-specific: D3D11 CopyResource
// on an immediate context is not D3D12 list recording, state transitions and
// fence retirement. Both paths publish the shared FramePair semantics.
class generic_d3d11_capture
{
public:
    void observe_constant_binding(UINT stage, UINT slot, ID3D11Buffer *buffer,
        std::uint64_t offset, std::uint64_t bytes)
    {
        if(enabled_ && jitter_source_.enabled() && !sweep_armed_ && !sweep_active_)
            jitter_source_.observe_constant_binding(context_.Get(),present_frame_,stage,slot,buffer,offset,bytes);
    }
    bool start(ID3D11Device *device, ID3D11DeviceContext *context,
        const std::wstring &directory, const std::wstring &preset_path,
        const d3d11_pair_renderer &renderer, std::string &status,
        bool load_default_preset = true);
    bool import_preset(const std::wstring &path, std::string &status);
    bool request_capture(d3d11_probe_label label) noexcept;
    void poll_generation(bool auto_preview = true);
    bool begin_generation();
    bool generation_running() const noexcept { return workflow_.generation_running(); }
    const preset_generation_result &generated() const noexcept { return workflow_.generated(); }
    bool preview_generated(std::size_t index);
    std::size_t preview_index() const noexcept { return workflow_.preview_index(); }
    bool preview_ready() const noexcept { return workflow_.preview_ready(serial_); }
    bool save_generated(const std::wstring &path, std::wstring &saved_path);
    const std::string &workflow_status() const noexcept { return workflow_.status(); }
    bool workflow_warning() const noexcept { return workflow_.status_warning(); }
    const std::string &preview_failures() const noexcept { return workflow_.preview_failures(); }
    bool native_observation_diagnostic() const noexcept { return native_observation_diagnostic_; }
    std::string native_diagnostic_report(const char *phase);
    void set_composition(display_mode mode, float wipe_position, bool enabled, float crop_position = 0.5F) noexcept;
    void set_stabilization_mode(temporal_jitter_compensation_mode mode) noexcept { alignment_mode_ = mode; }
    bool calibrate_jitter() { return jitter_source_.request_calibration(); }
    void set_jitter_enabled(bool value) { jitter_source_.set_enabled(value); }
    const std::string &jitter_status() const noexcept { return jitter_source_.status(); }
    bool jitter_calibrating() const noexcept { return jitter_source_.busy(); }
    void observe_present(std::uint64_t frame_id, ID3D11DeviceContext *context,
        ID3D11Texture2D *back_buffer) noexcept;
    bool acquire(d3d11_composition_pair &pair) noexcept;
    d3d11_runtime_match_status match_status() const noexcept;
    bool select_occurrence(std::uint32_t index) noexcept
    {
        const bool selected = probe_.select_runtime_occurrence(index);
        if (selected)
            pair_ready_ = false;
        return selected;
    }
    d3d11_probe_status capture_status() const noexcept;
    d3d11_probe_health health(ID3D11DeviceContext *context) const noexcept;
    bool started() const noexcept { return started_; }
    ID3D11DeviceContext *observed_context() const noexcept { return context_.Get(); }
    d3d11_action_probe &event_probe() noexcept { return probe_; }

private:
    bool native_observation_diagnostic_ = false;
    std::array<d3d11_native_hook_slot, 9> native_diagnostic_previous_slots_ = {};
    bool native_diagnostic_profile_valid_ = false;
    std::uint64_t native_diagnostic_checks_ = 0;
    static bool on_pair(void *owner, const d3d11_runtime_pair_candidate &candidate) noexcept;
    static void on_a(void *owner, ID3D11DeviceContext *context, d3d11_a_checkpoint checkpoint) noexcept;
    bool capture_pair(const d3d11_runtime_pair_candidate &candidate) noexcept;
    bool copy_view(ID3D11DeviceContext *context, ID3D11ShaderResourceView *source,
        Microsoft::WRL::ComPtr<ID3D11Texture2D> &texture,
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> &view,
        D3D11_TEXTURE2D_DESC &cached_desc) noexcept;
    bool ensure_display_target(ID3D11ShaderResourceView *b) noexcept;

    d3d11_action_probe probe_;
    generated_preset_workflow workflow_;
    std::wstring output_directory_;
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> a_texture_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> b_texture_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> a_view_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> b_view_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> aligned_a_view_;
    d3d11_temporal_alignment alignment_;
    d3d11_jitter_source jitter_source_;
    std::uint64_t present_frame_ = 0;
    temporal_jitter_compensation_mode alignment_mode_ = temporal_jitter_compensation_mode::automatic;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> display_texture_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> display_target_;
    D3D11_TEXTURE2D_DESC a_desc_ = {};
    D3D11_TEXTURE2D_DESC b_desc_ = {};
    D3D11_TEXTURE2D_DESC display_desc_ = {};
    const d3d11_pair_renderer *renderer_ = nullptr;
    display_mode mode_ = display_mode::full_b;
    float wipe_position_ = 0.5F;
    display_mode pair_mode_ = display_mode::full_b;
    float pair_wipe_position_ = 0.5F;
    float crop_position_ = 0.5F, pair_crop_position_ = 0.5F;
    std::uint64_t serial_ = 0;
    bool started_ = false;
    bool enabled_ = true;
    bool pair_ready_ = false;
    bool sweep_armed_ = false;
    bool sweep_active_ = false;
    bool sweep_failed_ = false;
    d3d11_probe_label sweep_label_ = d3d11_probe_label::effect_off;
    std::uint64_t sweep_id_ = 0;
    std::uint32_t sweep_frames_completed_ = 0;
    static constexpr std::uint32_t sweep_frames_total_ = 3;
};
} // namespace twinmeleon
