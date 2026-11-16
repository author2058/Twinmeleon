#include "generic_d3d11_capture.hpp"

#include <sstream>

namespace twinmeleon
{
namespace
{
std::string address_owner(std::uintptr_t address)
{
    HMODULE module = nullptr;
    if (address == 0 || !GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(address), &module))
        return "no-module";
    wchar_t path[32768] = {};
    const DWORD size = GetModuleFileNameW(module, path, static_cast<DWORD>(std::size(path)));
    if (size == 0 || size == std::size(path))
        return "module-path-unavailable";
    const std::wstring_view full(path, size);
    const auto filename = full.substr(full.find_last_of(L"\\/") + 1);
    const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
        filename.data(), static_cast<int>(filename.size()), nullptr, 0, nullptr, nullptr);
    if (bytes == 0)
        return "module-path-encoding-failed";
    std::string utf8(static_cast<std::size_t>(bytes), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, filename.data(),
            static_cast<int>(filename.size()), utf8.data(), bytes, nullptr, nullptr) != bytes)
        return "module-path-encoding-failed";
    std::ostringstream output;
    output << utf8 << "+0x" << std::hex
           << (address - reinterpret_cast<std::uintptr_t>(module));
    return output.str();
}
} // namespace

std::string generic_d3d11_capture::native_diagnostic_report(const char *phase)
{
    if (!native_observation_diagnostic_)
        return {};
    std::string error;
    if (!probe_.refresh_native_diagnostic(error))
        return "D3D11 native function-entry coverage failed: " + error;
    // Inspect the initial three-frame window and explicit three-frame captures.
    // Ordinary product operation does not read slots, resolve modules or log.
    if (!native_observation_diagnostic_ ||
        (present_frame_ > sweep_frames_total_ && !sweep_armed_ && !sweep_active_))
        return {};
    ++native_diagnostic_checks_;
    const auto slots = probe_.native_hook_slots(context_.Get());
    if (native_diagnostic_profile_valid_ && slots == native_diagnostic_previous_slots_)
        return {};
    const auto health = probe_.health(context_.Get());
    std::ostringstream output;
    output << "D3D11 native slots: phase=" << phase << ", check=" << native_diagnostic_checks_
           << ", frame=" << present_frame_ << ", context=0x" << std::hex << health.probe_context
           << ", table=0x" << health.present_vtable << std::dec
           << ", observer_entries=" << health.hook_entries
           << ", capture_entries=" << health.capture_hook_entries
           << ", entry_hooks_intact=" << health.hooks_intact;
    for (std::size_t i = 0; i < slots.size(); ++i)
    {
        const auto &entry = slots[i];
        if (native_diagnostic_profile_valid_ && entry == native_diagnostic_previous_slots_[i])
            continue;
        output << " [slot=" << entry.index << ", address=0x" << std::hex << entry.address
               << ", previous=0x" << native_diagnostic_previous_slots_[i].current
               << ", current=0x" << entry.current << ", expected=0x" << entry.expected
               << ", original=0x" << entry.original << std::dec
               << ", current_owner=" << address_owner(entry.current)
               << ", original_owner=" << address_owner(entry.original) << ']';
    }
    native_diagnostic_previous_slots_ = slots;
    native_diagnostic_profile_valid_ = true;
    return output.str();
}
} // namespace twinmeleon
