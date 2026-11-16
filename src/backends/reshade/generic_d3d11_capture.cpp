#include "generic_d3d11_capture.hpp"

#include "../../compositor/d3d11_display_compositor.hpp"
#include "../../compositor/d3d11_pair_renderer.hpp"
#include "../../compositor/graphics_surface_helpers.hpp"
#include "../../discovery/d3d11_embedded_preset_generator.hpp"

#include <algorithm>

namespace twinmeleon
{
bool generic_d3d11_capture::start(ID3D11Device *device, ID3D11DeviceContext *context,
    const std::wstring &directory, const std::wstring &preset_path,
    const d3d11_pair_renderer &renderer, std::string &status, bool load_default_preset)
{
    if (device == nullptr || context == nullptr || directory.empty())
    {
        status = "D3D11 device, context or addon directory is unavailable.";
        return false;
    }
    device_ = device;
    context_ = context;
    renderer_ = &renderer;
    output_directory_ = directory;
    probe_.set_output_directory(directory.c_str());
    probe_.set_runtime_pair_callback(&on_pair, this);
    probe_.set_runtime_a_callback(&on_a, this);
    // Diagnostic-only comparison of native calls with the ReShade proxy events.
    // Reuse the existing action recorder, without silently changing the normal
    // event source or loading a potentially unsafe preset on the new source.
    wchar_t diagnostic_value[2] = {};
    native_observation_diagnostic_ = GetEnvironmentVariableW(
        L"TWMN_DIAG_D3D11_NATIVE_SOURCE", diagnostic_value, 2) == 1 &&
        diagnostic_value[0] == L'1';
    std::string diagnostic_error;
    if (!(native_observation_diagnostic_ ? probe_.install_native_diagnostic(context, diagnostic_error)
                                         : probe_.attach_event_source(context)))
    {
        status = native_observation_diagnostic_
            ? "D3D11 native diagnostic observer installation failed: " + diagnostic_error
            : "D3D11 low-level event source could not be attached.";
        return false;
    }
    started_ = true;
    if (native_observation_diagnostic_ || !load_default_preset)
    {
        status = native_observation_diagnostic_
            ? "D3D11 native observation diagnostic ready; no preset loaded."
            : "D3D11 low-level event source ready without a preset.";
        wchar_t auto_capture[2] = {};
        if (native_observation_diagnostic_ && GetEnvironmentVariableW(
                L"TWMN_DIAG_D3D11_AUTO_CAPTURE", auto_capture, 2) == 1 && auto_capture[0] == L'1')
            request_capture(d3d11_probe_label::effect_on);
        return true;
    }
    const std::wstring path = preset_path.empty()
        ? directory + L"Twinmeleon.Active.d3d11.twab" : preset_path;
    if (!import_preset(path, status))
    {
        // Keep the observer available for an explicit local TWAB import or
        // ON/OFF capture, but never publish an unmatched frame pair.
        status = "D3D11 low-level event source ready; " + status;
    }
    else
        status += " Low-level event source ready.";
    return true;
}

bool generic_d3d11_capture::import_preset(const std::wstring &path, std::string &status)
{
    if (native_observation_diagnostic_)
    {
        status = "Native observation diagnostic does not load or execute TWAB presets.";
        return false;
    }
    if (!started_ || path.empty())
    {
        status = "D3D11 observer is not ready or the TWAB path is empty.";
        return false;
    }
    d3d11_runtime_preset_load_result result = probe_.load_runtime_preset(path.c_str());
    if (result.loaded && result.requires_environment_gate)
    {
        const runtime_preset_environment environment =
            runtime_preset_environment::current_process();
        result = probe_.load_runtime_preset(path.c_str(), &environment);
    }
    if (!result.loaded)
    {
        status = "D3D11 TWAB rejected (reason " +
            std::to_string(static_cast<unsigned int>(result.failure)) +
            ", line " + std::to_string(result.line) + ").";
        return false;
    }
    pair_ready_ = false;
    jitter_source_.set_preset(path);
    workflow_.imported("Local D3D11 TWAB loaded. Check the live A/B result before relying on it.");
    status = "D3D11 TWAB schema " + std::to_string(result.schema_version) + " loaded.";
    return true;
}

bool generic_d3d11_capture::request_capture(d3d11_probe_label label) noexcept
{
    if (!started_ || workflow_.generation_running() || sweep_armed_ || sweep_active_ ||
        effect_capture_busy(probe_.status().state))
        return false;
    if (label == d3d11_probe_label::troubleshoot)
        return probe_.request_capture(label);
    sweep_label_ = label;
    sweep_id_ = GetTickCount64();
    if (sweep_id_ == 0)
        sweep_id_ = 1;
    sweep_frames_completed_ = 0;
    sweep_failed_ = false;
    sweep_armed_ = true;
    workflow_.capture_requested(label == d3d11_probe_label::effect_on, sweep_id_);
    return true;
}

void generic_d3d11_capture::poll_generation(bool auto_preview)
{
    const auto capture = capture_status();
    if (capture.state == d3d11_probe_state::captured &&
        capture.sweep_frames_completed == sweep_frames_total_)
        workflow_.capture_completed(capture.label == d3d11_probe_label::effect_on, capture.sweep_id);
    workflow_.poll_generation([this](std::size_t index) { return preview_generated(index); }, auto_preview);
}

bool generic_d3d11_capture::begin_generation()
{
    poll_generation();
    return workflow_.begin_generation(output_directory_,
        &generate_d3d11_resource_chain_presets, sweep_armed_ || sweep_active_);
}

bool generic_d3d11_capture::preview_generated(std::size_t index)
{
    if (native_observation_diagnostic_)
        return false;
    const bool activated = workflow_.preview(index, serial_, [this](const std::string &program) {
        const auto result = probe_.load_runtime_preset_content(program);
        return std::pair{result.loaded, static_cast<unsigned int>(result.failure)};
    });
    if (activated)
    {
        pair_ready_ = false;
        jitter_source_.set_preset(L"");
    }
    return activated;
}

bool generic_d3d11_capture::save_generated(
    const std::wstring &path, std::wstring &saved_path)
{
    const bool saved = workflow_.save_to(path, serial_, saved_path, true);
    if (saved) jitter_source_.save_for_preset(saved_path);
    return saved;
}

void generic_d3d11_capture::set_composition(
    display_mode mode, float wipe_position, bool enabled, float crop_position) noexcept
{
    mode_ = mode;
    wipe_position_ = std::clamp(wipe_position, 0.0F, 1.0F);
    crop_position_ = std::clamp(crop_position, 0.0F, 1.0F);
    enabled_ = enabled;
    if (!enabled)
        pair_ready_ = false;
}

void generic_d3d11_capture::observe_present(
    std::uint64_t frame_id, ID3D11DeviceContext *context,
    ID3D11Texture2D *back_buffer) noexcept
{
    if (!started_ || context_.Get() != context)
        return;
    present_frame_ = frame_id;
    jitter_source_.poll();
    probe_.observe_present_before(frame_id, context, back_buffer);
    if (sweep_armed_)
    {
        sweep_armed_ = false;
        sweep_active_ = probe_.request_capture(sweep_label_, sweep_id_, 0);
        sweep_failed_ = !sweep_active_;
        return;
    }
    if (!sweep_active_)
        return;
    const auto capture = probe_.status();
    if (capture.state != d3d11_probe_state::captured)
    {
        sweep_active_ = false;
        sweep_failed_ = true;
        return;
    }
    ++sweep_frames_completed_;
    if (sweep_frames_completed_ == sweep_frames_total_)
    {
        sweep_active_ = false;
        return;
    }
    if (!probe_.request_capture(sweep_label_, sweep_id_, sweep_frames_completed_))
    {
        sweep_active_ = false;
        sweep_failed_ = true;
    }
}

bool generic_d3d11_capture::acquire(d3d11_composition_pair &pair) noexcept
{
    if (!pair_ready_ || aligned_a_view_ == nullptr || b_view_ == nullptr)
        return false;
    pair.a = aligned_a_view_;
    pair.b = b_view_;
    pair.serial = serial_;
    pair.mode = pair_mode_;
    pair.wipe_position = pair_wipe_position_;
    pair.crop_position = pair_crop_position_;
    pair.animation=renderer_->completed_layout(1);
    pair_ready_ = false;
    return true;
}

d3d11_runtime_match_status generic_d3d11_capture::match_status() const noexcept
{
    return probe_.runtime_status();
}

d3d11_probe_status generic_d3d11_capture::capture_status() const noexcept
{
    auto result = probe_.status();
    if (sweep_armed_)
        result.state = d3d11_probe_state::armed;
    else if (sweep_failed_)
        result.state = d3d11_probe_state::failed;
    result.sweep_id = sweep_id_;
    result.sweep_frames_completed = sweep_frames_completed_;
    result.sweep_frames_total = sweep_id_ != 0 ? sweep_frames_total_ : 0;
    return result;
}

d3d11_probe_health generic_d3d11_capture::health(
    ID3D11DeviceContext *context) const noexcept
{
    return probe_.health(context);
}

bool generic_d3d11_capture::on_pair(
    void *owner, const d3d11_runtime_pair_candidate &candidate) noexcept
{
    return owner != nullptr &&
        static_cast<generic_d3d11_capture *>(owner)->capture_pair(candidate);
}

void generic_d3d11_capture::on_a(void *owner, ID3D11DeviceContext *context,
    d3d11_a_checkpoint checkpoint) noexcept
{
    auto &self = *static_cast<generic_d3d11_capture *>(owner);
    if (self.sweep_armed_ || self.sweep_active_) return;
    if (self.alignment_mode_ != temporal_jitter_compensation_mode::zero || self.jitter_source_.busy())
    {
        if (checkpoint == d3d11_a_checkpoint::input_bound)
            self.jitter_source_.snapshot_at_input(self.present_frame_);
        else
            self.jitter_source_.snapshot_at_a(context, self.present_frame_);
    }
}

bool generic_d3d11_capture::copy_view(ID3D11DeviceContext *context,
    ID3D11ShaderResourceView *source,
    Microsoft::WRL::ComPtr<ID3D11Texture2D> &texture,
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> &view,
    D3D11_TEXTURE2D_DESC &cached_desc) noexcept
{
    if (context == nullptr || source == nullptr || device_ == nullptr)
        return false;
    Microsoft::WRL::ComPtr<ID3D11Resource> source_resource;
    source->GetResource(&source_resource);
    Microsoft::WRL::ComPtr<ID3D11Texture2D> source_texture;
    if (source_resource == nullptr ||
        FAILED(source_resource.As(&source_texture)))
        return false;
    D3D11_TEXTURE2D_DESC desc = {};
    source_texture->GetDesc(&desc);
    D3D11_SHADER_RESOURCE_VIEW_DESC view_desc = {};
    source->GetDesc(&view_desc);
    if (desc.Width == 0 || desc.Height == 0 || desc.MipLevels != 1 ||
        desc.ArraySize != 1 || desc.SampleDesc.Count != 1 ||
        view_desc.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D)
        return false;
    if (texture == nullptr || view == nullptr || !same_copy_surface_shape(cached_desc, desc))
    {
        view.Reset();
        texture.Reset();
        D3D11_TEXTURE2D_DESC copy_desc = desc;
        copy_desc.Usage = D3D11_USAGE_DEFAULT;
        copy_desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        copy_desc.CPUAccessFlags = 0;
        copy_desc.MiscFlags = 0;
        if (FAILED(device_->CreateTexture2D(&copy_desc, nullptr, &texture)) ||
            FAILED(device_->CreateShaderResourceView(texture.Get(), &view_desc, &view)))
            return false;
        cached_desc = desc;
    }
    context->CopyResource(texture.Get(), source_texture.Get());
    return true;
}

bool generic_d3d11_capture::ensure_display_target(ID3D11ShaderResourceView *b) noexcept
{
    if (b == nullptr || device_ == nullptr)
        return false;
    Microsoft::WRL::ComPtr<ID3D11Resource> resource;
    b->GetResource(&resource);
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    if (resource == nullptr || FAILED(resource.As(&texture)))
        return false;
    D3D11_TEXTURE2D_DESC desc = {};
    texture->GetDesc(&desc);
    D3D11_SHADER_RESOURCE_VIEW_DESC srv_desc = {};
    b->GetDesc(&srv_desc);
    if (desc.Width == 0 || desc.Height == 0 || desc.MipLevels != 1 ||
        desc.ArraySize != 1 || desc.SampleDesc.Count != 1 ||
        srv_desc.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D)
        return false;
    if (display_texture_ != nullptr && display_target_ != nullptr &&
        same_copy_surface_shape(display_desc_, desc))
        return true;
    display_target_.Reset();
    display_texture_.Reset();
    D3D11_TEXTURE2D_DESC output_desc = desc;
    output_desc.Usage = D3D11_USAGE_DEFAULT;
    output_desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    output_desc.CPUAccessFlags = 0;
    output_desc.MiscFlags = 0;
    if (FAILED(device_->CreateTexture2D(&output_desc, nullptr, &display_texture_)))
        return false;
    D3D11_RENDER_TARGET_VIEW_DESC rtv_desc = {};
    rtv_desc.Format = srv_desc.Format;
    rtv_desc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    if (FAILED(device_->CreateRenderTargetView(
            display_texture_.Get(), &rtv_desc, &display_target_)))
        return false;
    display_desc_ = desc;
    return true;
}

bool generic_d3d11_capture::capture_pair(
    const d3d11_runtime_pair_candidate &candidate) noexcept
{
    // Like the D3D12 discovery path, record the game's untouched ON/OFF
    // commands. A live Wipe/Full A copy here would become part of the trace.
    if (sweep_armed_ || sweep_active_)
    {
        pair_ready_ = false;
        return true;
    }
    if (!started_ || !enabled_ || renderer_ == nullptr ||
        candidate.context == nullptr || candidate.a == nullptr ||
        candidate.b == nullptr || candidate.b_resource == nullptr)
        return false;
    pair_ready_ = false;
    if (!copy_view(candidate.context, candidate.a, a_texture_, a_view_, a_desc_) ||
        !copy_view(candidate.context, candidate.b, b_texture_, b_view_, b_desc_))
        return false;
    const auto alignment_mode=jitter_source_.enabled()?alignment_mode_:temporal_jitter_compensation_mode::zero;
    jitter_source_.evaluate_pair(candidate.context, a_view_.Get(), candidate.a_width,
        candidate.a_height, alignment_mode);
    if (!alignment_.normalize(candidate.context, a_view_.Get(), b_view_.Get(),
            alignment_mode, aligned_a_view_, jitter_source_.result(), true))
        return false;

    const display_mode mode = mode_;
    const float wipe_position = wipe_position_;
    const auto& completed=renderer_->completed_layout(1);
    if (mode != display_mode::full_b || layout_animation_duration.load(std::memory_order_relaxed)>0 ||
        !completed.valid || completed.active || completed.to_layout!=static_cast<unsigned>(pair_layout::full_b))
    {
        if (!ensure_display_target(candidate.b))
            return false;
        d3d11_display_compositor compositor;
        compositor.set_mode(mode);
        compositor.set_wipe_position(wipe_position);
        compositor.set_crop_position(crop_position_);
        compositor.set_divider_enabled(false);
        if (!compositor.present(*renderer_, candidate.context, display_target_.Get(),
                aligned_a_view_.Get(), b_view_.Get(), candidate.b_width, candidate.b_height, false))
            return false;
        candidate.context->CopyResource(candidate.b_resource, display_texture_.Get());
    }
    pair_mode_ = mode;
    pair_wipe_position_ = wipe_position;
    pair_crop_position_ = crop_position_;
    ++serial_;
    pair_ready_ = true;
    // Discovery may visit several provisional A checkpoints before any actual
    // pair succeeds. Start automatic calibration only after a usable pair, so
    // startup/partial constant history is never treated as a full game frame.
    if (alignment_mode_ == temporal_jitter_compensation_mode::automatic)
        jitter_source_.begin_automatic_calibration();
    return true;
}
} // namespace twinmeleon
