#pragma once

#include <Windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <cstdio>
#include <cstdint>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include "logging.hpp"

namespace twinmeleon
{
inline std::wstring session_breadcrumb_path(HMODULE module)
{
    std::wstring path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    if (length == 0 || length >= path.size())
        return {};
    path.resize(length);
    const std::size_t separator = path.find_last_of(L"\\/");
    if (separator == std::wstring::npos)
        return {};
    path.resize(separator + 1);
    return (logging::DefaultDirectory(module)/L"session-breadcrumb.jsonl").native();
}

// Lifecycle records enter the same bounded async logger as other game diagnostics.
inline bool append_session_breadcrumb(
    const std::wstring &log_path, const char *component, const char *stage,
    std::string_view details = {})
{
    if (log_path.empty() || component == nullptr || stage == nullptr)
        return false;

    std::wstring executable(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    if (length == 0 || length >= executable.size())
        return false;
    executable.resize(length);
    const int byte_count = WideCharToMultiByte(
        CP_UTF8, WC_ERR_INVALID_CHARS, executable.c_str(), static_cast<int>(executable.size()),
        nullptr, 0, nullptr, nullptr);
    if (byte_count <= 0)
        return false;
    std::string executable_utf8(static_cast<std::size_t>(byte_count), '\0');
    if (WideCharToMultiByte(
            CP_UTF8, WC_ERR_INVALID_CHARS, executable.c_str(), static_cast<int>(executable.size()),
            executable_utf8.data(), byte_count, nullptr, nullptr) != byte_count)
        return false;

    SYSTEMTIME utc = {};
    GetSystemTime(&utc);
    char timestamp[32] = {};
    const int formatted = std::snprintf(
        timestamp, sizeof(timestamp), "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
        utc.wYear, utc.wMonth, utc.wDay, utc.wHour, utc.wMinute, utc.wSecond, utc.wMilliseconds);
    if (formatted <= 0 || formatted >= static_cast<int>(sizeof(timestamp)))
        return false;
    const std::string line = std::string("utc=") + timestamp + " pid=" +
        std::to_string(GetCurrentProcessId()) + " component=" + component +
        " stage=" + stage + " host_exe=" + executable_utf8 +
        (details.empty() ? "" : " ") + std::string(details) + "\r\n";

    if(!logging::Configured() && !logging::Configure(std::filesystem::path(log_path).parent_path(),"game"))return false;
    logging::Write(logging::Level::info,line);
    return true;
}

inline std::string format_driver_umd_version(LARGE_INTEGER version)
{
    return std::to_string(HIWORD(version.HighPart)) + '.' +
        std::to_string(LOWORD(version.HighPart)) + '.' +
        std::to_string(HIWORD(version.LowPart)) + '.' +
        std::to_string(LOWORD(version.LowPart));
}

class session_diagnostics
{
public:
    void configure(std::wstring log_path, const char *component)
    {
        log_path_ = std::move(log_path);
        component_ = component;
    }

    bool adapter(ID3D11Device *device)
    {
        if (adapter_reported_ || device == nullptr)
            return true;
        adapter_reported_ = true;
        Microsoft::WRL::ComPtr<IDXGIDevice> dxgi_device;
        Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
        if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgi_device))) ||
            FAILED(dxgi_device->GetAdapter(&adapter)))
            return write("adapter", "driver_umd_version=unavailable reason=adapter_query_failed");

        DXGI_ADAPTER_DESC desc = {};
        if (FAILED(adapter->GetDesc(&desc)))
            return write("adapter", "driver_umd_version=unavailable reason=adapter_description_failed");
        std::ostringstream details;
        details << "vendor_id=" << desc.VendorId << " device_id=" << desc.DeviceId
                << " adapter_luid=" << static_cast<std::uint32_t>(desc.AdapterLuid.HighPart)
                << ':' << static_cast<std::uint32_t>(desc.AdapterLuid.LowPart);
        LARGE_INTEGER driver = {};
        const HRESULT result = adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &driver);
        if (SUCCEEDED(result))
            details << " driver_umd_version=" << format_driver_umd_version(driver);
        else
            details << " driver_umd_version=unavailable hresult=" << static_cast<std::uint32_t>(result);
        return write("adapter", details.str());
    }

    bool audience_config(bool enabled)
    {
        if (audience_config_known_ && audience_config_enabled_ == enabled)
            return true;
        audience_config_known_ = true;
        audience_config_enabled_ = enabled;
        return write("audience-config", enabled ? "enabled=1" : "enabled=0");
    }

    // A sender is initialized, not necessarily connected to an OBS receiver.
    bool sender_initialized(bool initialized)
    {
        if (sender_known_ && sender_initialized_ == initialized)
            return true;
        sender_known_ = true;
        sender_initialized_ = initialized;
        bool cleared = true;
        if (!initialized && audience_surface_known_)
        {
            audience_surface_known_ = false;
            cleared = write("audience-surface", "size=none");
        }
        const bool sender_recorded = write(
            "audience-sender", initialized ? "initialized=1" : "initialized=0");
        return cleared && sender_recorded;
    }

    bool player_surface(std::uint32_t width, std::uint32_t height)
    {
        return surface("player-surface", width, height, player_width_, player_height_);
    }

    // Only report the dimensions after a frame was actually published.
    bool audience_surface(std::uint32_t width, std::uint32_t height)
    {
        if (width == 0 || height == 0 ||
            (audience_surface_known_ && audience_width_ == width && audience_height_ == height))
            return true;
        audience_surface_known_ = true;
        audience_width_ = width;
        audience_height_ = height;
        return write("audience-surface", "size=" + std::to_string(width) + "x" + std::to_string(height));
    }

private:
    bool write(const char *stage, std::string_view details) const
    {
        return append_session_breadcrumb(log_path_, component_, stage, details);
    }

    bool surface(const char *stage, std::uint32_t width, std::uint32_t height,
        std::uint32_t &last_width, std::uint32_t &last_height)
    {
        if (width == 0 || height == 0 || (last_width == width && last_height == height))
            return true;
        last_width = width;
        last_height = height;
        return write(stage, "size=" + std::to_string(width) + "x" + std::to_string(height));
    }

    std::wstring log_path_;
    const char *component_ = "unknown";
    std::uint32_t player_width_ = 0;
    std::uint32_t player_height_ = 0;
    std::uint32_t audience_width_ = 0;
    std::uint32_t audience_height_ = 0;
    bool adapter_reported_ = false;
    bool audience_config_known_ = false;
    bool audience_config_enabled_ = false;
    bool sender_known_ = false;
    bool sender_initialized_ = false;
    bool audience_surface_known_ = false;
};
} // namespace twinmeleon
