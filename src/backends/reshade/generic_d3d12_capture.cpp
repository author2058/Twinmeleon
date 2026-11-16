#include "generic_d3d12_capture.hpp"
#include "../../compositor/graphics_surface_helpers.hpp"
#include "../../discovery/d3d12_embedded_preset_generator.hpp"
#include "../../discovery/runtime_preset_metadata.hpp"

#include <dxgi1_2.h>

#include <filesystem>

namespace twinmeleon
{
generic_d3d12_capture::~generic_d3d12_capture()
{
    if (a_handle_ != nullptr) CloseHandle(a_handle_);
    if (b_handle_ != nullptr) CloseHandle(b_handle_);
}

bool generic_d3d12_capture::request_discovery_capture(discovery_capture_label label) noexcept
{
    if (!started_ || workflow_.generation_running() || !recorder_.request_capture_sweep(label))
        return false;
    const std::uint64_t sweep = recorder_.status().sweep_id;
    workflow_.capture_requested(label == discovery_capture_label::effect_on, sweep);
    return true;
}

void generic_d3d12_capture::poll_discovery(bool auto_preview)
{
    const discovery_capture_status capture = recorder_.status();
    if (capture.state == discovery_capture_state::captured)
        workflow_.capture_completed(capture.label == discovery_capture_label::effect_on, capture.sweep_id);
    workflow_.poll_generation([this](std::size_t index) { return preview_generated(index); }, auto_preview);
}

bool generic_d3d12_capture::begin_generation()
{
    poll_discovery();
    return workflow_.begin_generation(output_directory_,
        &generate_d3d12_resource_chain_presets, false);
}

bool generic_d3d12_capture::preview_generated(std::size_t index)
{
    return workflow_.preview(index, recorder_.runtime_status().completed_pairs,
        [this](const std::string &program) {
            const auto result = recorder_.load_runtime_preset_content(program);
            if (result.loaded) recorder_.set_jitter_preset(L"");
            return std::pair{result.loaded, static_cast<unsigned int>(result.failure)};
        });
}

bool generic_d3d12_capture::save_generated(
    const std::wstring &path, std::wstring &saved_path)
{
    const bool saved = workflow_.save_to(path,
        recorder_.runtime_status().completed_pairs, saved_path, true);
    if (saved) recorder_.save_jitter_for_preset(saved_path);
    return saved;
}

bool generic_d3d12_capture::import_preset(const std::wstring &path)
{
    if (!started_ || path.empty())
        return false;
    auto single = recorder_.load_runtime_preset(path.c_str());
    if (single.requires_environment_gate)
    {
        const runtime_preset_environment environment = runtime_preset_environment::current_process();
        single = recorder_.load_runtime_preset(path.c_str(), &environment);
    }
    if (!single.loaded && single.failure == d3d12_runtime_preset_failure::invalid_header)
    {
        const auto bundle = recorder_.load_runtime_preset_bundle(path.c_str());
        if (!bundle.loaded)
        {
            workflow_.set_status("TWAB rejected (bundle reason " +
                std::to_string(static_cast<unsigned int>(bundle.failure)) + ").");
            return false;
        }
    }
    else if (!single.loaded)
    {
        workflow_.set_status("TWAB rejected (preset reason " +
            std::to_string(static_cast<unsigned int>(single.failure)) + ").");
        return false;
    }
    workflow_.imported("Local TWAB loaded. Check the live A/B result before relying on it.");
    recorder_.set_jitter_preset(path);
    return true;
}

bool generic_d3d12_capture::set_observation_enabled(bool enabled) noexcept
{
    return !started_ || recorder_.set_observation_enabled(enabled);
}

bool generic_d3d12_capture::quiesce_runtime_gpu(std::uint32_t timeout_milliseconds) noexcept
{
    return !started_ || recorder_.quiesce_runtime_gpu(timeout_milliseconds);
}

bool generic_d3d12_capture::start(const std::wstring &preset_path, std::string &status,
    bool load_default_preset, bool descriptor_content)
{
    if (started_)
    {
        status = status_;
        return true;
    }

    const std::size_t separator = preset_path.find_last_of(L"\\/");
    if (separator != std::wstring::npos)
    {
        const std::wstring output_directory = preset_path.substr(0, separator + 1);
        recorder_.set_output_directory(output_directory.c_str());
        output_directory_ = output_directory;
    }

    d3d12_runtime_preset_load_result single = {};
    if (load_default_preset)
    {
        single = recorder_.load_runtime_preset(preset_path.c_str());
        if (single.requires_environment_gate)
        {
            const runtime_preset_environment environment = runtime_preset_environment::current_process();
            single = recorder_.load_runtime_preset(preset_path.c_str(), &environment);
        }
    }
    bool bundle_loaded = false;
    if (load_default_preset && !single.loaded)
    {
        if (single.failure == d3d12_runtime_preset_failure::invalid_header)
        {
            const d3d12_runtime_bundle_load_result bundle = recorder_.load_runtime_preset_bundle(preset_path.c_str());
            bundle_loaded = bundle.loaded;
            if (!bundle_loaded)
                status_ = "D3D12 candidate bundle rejected (line " + std::to_string(bundle.line) +
                    ", reason " + std::to_string(static_cast<unsigned int>(bundle.failure)) + ").";
        }
        else
            status_ = "D3D12 preset unavailable (line " + std::to_string(single.line) +
                ", reason " + std::to_string(static_cast<unsigned int>(single.failure)) + ").";
    }

    const d3d12_observer_initialization_result observer = recorder_.initialize_generic_observer(descriptor_content);
    if (!observer.initialized)
    {
        status_ = "D3D12 observer initialization failed (stage " +
            std::to_string(static_cast<unsigned int>(observer.failed_stage)) + ", HRESULT " +
            std::to_string(static_cast<unsigned int>(observer.hresult)) + ").";
        status = status_;
        return false;
    }
    started_ = true;
    if (single.loaded || bundle_loaded) recorder_.set_jitter_preset(preset_path);
    if (single.loaded)
        status_ = "D3D12 preset loaded; waiting for the effect boundary.";
    else if (bundle_loaded)
        status_ = "D3D12 candidate bundle loaded; waiting for a stable candidate.";
    else if (!load_default_preset)
        status_ = "D3D12 command observer ready without a preset.";
    status = status_;
    return true;
}

bool generic_d3d12_capture::prepare(ID3D11Device *device, ID3D11Texture2D *back_buffer)
{
    if (!started_ || device == nullptr || back_buffer == nullptr)
        return false;
    if (surface_reconfiguration_failed_)
        return false;
    D3D11_TEXTURE2D_DESC back_buffer_desc = {};
    back_buffer->GetDesc(&back_buffer_desc);
    // Bundle selection precedes shared-surface creation. Present dimensions
    // must be known before evaluating a surface_dimensions=present candidate.
    recorder_.set_runtime_present_dimensions(back_buffer_desc.Width, back_buffer_desc.Height);
    d3d12_runtime_surface_requirement requirement;
    if (!recorder_.runtime_surface_requirement(
            requirement, back_buffer_desc.Width, back_buffer_desc.Height))
        return false; // A bundle may still be selecting its branch.
    if (back_buffer_desc.SampleDesc.Count != 1)
    {
        status_ = "Multisampled ReShade backbuffers are not supported; original output is preserved.";
        return false;
    }
    const bool reconfigure = generation_ != 0;
    if (reconfigure)
    {
        if (device_.Get() == device && width_ == requirement.width && height_ == requirement.height &&
            format_ == requirement.format)
            return true;
        // The first matching occurrence can be a menu-sized effect resource.
        // A later scene may select the same boundary at a different size. Stop
        // recording and fence the matched queue before replacing either shared
        // surface; command lists already submitted may still reference them.
        if (!recorder_.quiesce_runtime_gpu(2000))
        {
            surface_reconfiguration_failed_ = true;
            status_ = "D3D12 surface changed, but GPU idleness could not be proven; capture stopped.";
            return false;
        }
    }

    D3D11_TEXTURE2D_DESC desc = {};
    desc.Width = requirement.width;
    desc.Height = requirement.height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = requirement.format;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> a;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> b;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> a_view;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> b_view;
    Microsoft::WRL::ComPtr<IDXGIResource1> a_resource;
    Microsoft::WRL::ComPtr<IDXGIResource1> b_resource;
    HANDLE a_handle = nullptr;
    HANDLE b_handle = nullptr;
    D3D11_SHADER_RESOURCE_VIEW_DESC view = {};
    view.Format = compatible_view_format(requirement.format);
    view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    view.Texture2D.MipLevels = 1;

    HRESULT result = device->CreateTexture2D(&desc, nullptr, &a);
    if (SUCCEEDED(result)) result = device->CreateTexture2D(&desc, nullptr, &b);
    if (SUCCEEDED(result)) result = device->CreateShaderResourceView(a.Get(), &view, &a_view);
    if (SUCCEEDED(result)) result = device->CreateShaderResourceView(b.Get(), &view, &b_view);
    if (SUCCEEDED(result)) result = a.As(&a_resource);
    if (SUCCEEDED(result)) result = b.As(&b_resource);
    if (SUCCEEDED(result))
        result = a_resource->CreateSharedHandle(nullptr,
            DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr, &a_handle);
    if (SUCCEEDED(result))
        result = b_resource->CreateSharedHandle(nullptr,
            DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr, &b_handle);
    if (FAILED(result) || a_handle == nullptr || b_handle == nullptr)
    {
        if (a_handle != nullptr) CloseHandle(a_handle);
        if (b_handle != nullptr) CloseHandle(b_handle);
        if (reconfigure)
            surface_reconfiguration_failed_ = true;
        status_ = "D3D11/D3D12 shared surfaces failed (HRESULT " +
            std::to_string(static_cast<unsigned int>(result)) + "); original output is preserved.";
        return false;
    }
    const std::uint64_t next_generation = reconfigure ? generation_ + 1 : 1;
    if (!recorder_.configure_runtime_shared_surfaces(
            a_handle, b_handle, next_generation, back_buffer_desc.Width, back_buffer_desc.Height))
    {
        CloseHandle(a_handle);
        CloseHandle(b_handle);
        if (reconfigure)
            surface_reconfiguration_failed_ = true;
        status_ = "D3D12 matcher rejected shared surfaces; original output is preserved.";
        return false;
    }
    if (reconfigure)
    {
        if (a_handle_ != nullptr) CloseHandle(a_handle_);
        if (b_handle_ != nullptr) CloseHandle(b_handle_);
    }
    device_ = device;
    a_texture_ = a;
    b_texture_ = b;
    a_view_ = a_view;
    b_view_ = b_view;
    a_handle_ = a_handle;
    b_handle_ = b_handle;
    format_ = requirement.format;
    width_ = requirement.width;
    height_ = requirement.height;
    generation_ = next_generation;
    if (reconfigure && !recorder_.set_observation_enabled(true))
    {
        surface_reconfiguration_failed_ = true;
        status_ = "D3D12 surfaces resized, but observation could not resume; capture stopped.";
        return false;
    }
    status_ = "D3D12 boundary surfaces ready; waiting for a captured pair.";
    return true;
}

bool generic_d3d12_capture::acquire(d3d11_composition_pair &pair)
{
    recorder_.poll_completion();
    // DX12 completion and shared-surface generation are proven here, before
    // publishing the common owning view. The consumer never owns DX12 handles.
    d3d12_runtime_pair captured;
    if (!recorder_.acquire_runtime_pair(captured) || captured.surface_generation != generation_ ||
        captured.width != width_ || captured.height != height_ || captured.format != format_)
        return false;
    pair = { a_view_, b_view_, captured.serial,
        captured.composition.mode, captured.composition.wipe_position, captured.composition.crop_position,captured.composition.animation };
    status_ = "D3D12 A/B boundary matched and captured.";
    return true;
}

void generic_d3d12_capture::set_composition(
    display_mode mode, float wipe_position, bool divider,
    bool writeback_enabled, float crop_position) noexcept
{
    recorder_.set_runtime_composition(mode, wipe_position, divider, writeback_enabled, crop_position);
}
} // namespace twinmeleon
