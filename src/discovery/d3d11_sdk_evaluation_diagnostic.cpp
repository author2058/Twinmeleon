#include "d3d11_sdk_evaluation_diagnostic.hpp"
#include "d3d11_action_probe.hpp"
#include "d3d11_native_entry_hooks.hpp"
#include "win32_file_write.hpp"

#include <atomic>
#include <sstream>

namespace twinmeleon
{
namespace
{
// Only the exported ABI is used; no NGX SDK headers or NVIDIA implementation
// code are included, copied or linked. All opaque parameters pass unchanged.
using evaluate_fn = unsigned int(WINAPI *)(ID3D11DeviceContext *, const void *, const void *, void *);
evaluate_fn original_driver = nullptr, original_feature = nullptr;
std::atomic<d3d11_action_probe *> diagnostic_probe = nullptr;
std::atomic<std::uint64_t> driver_calls = 0, feature_calls = 0;
std::wstring report_path;
bool feature_installed = false;

void write_context_identity(std::ostringstream &output, ID3D11DeviceContext *context,
    const d3d11_probe_health &health)
{
    // ReShade's pinned source exposes this diagnostic unwrapping IID. Query it
    // only to distinguish its proxy from the native object; never use SDK
    // object identity to select a TWAB boundary or to admit capture events.
    static constexpr GUID unwrapped_iid = {0x7f2c9a11, 0x3b4e, 0x4d6a,
        {0x81, 0x2f, 0x5e, 0x9c, 0xd3, 0x7a, 0x1b, 0x42}};
    IUnknown *unwrapped = nullptr;
    const HRESULT unwrap_result = context->QueryInterface(unwrapped_iid,
        reinterpret_cast<void **>(&unwrapped));
    const auto unwrapped_address = reinterpret_cast<std::uintptr_t>(unwrapped);
    if (unwrapped != nullptr)
        unwrapped->Release();
    auto probe_context = reinterpret_cast<ID3D11DeviceContext *>(health.probe_context);
    void **sdk_table = *reinterpret_cast<void ***>(context);
    void **probe_table = *reinterpret_cast<void ***>(probe_context);
    output << ",\"context_type\":" << context->GetType()
           << ",\"probe_context\":" << health.probe_context
           << ",\"unwrap_result\":" << unwrap_result
           << ",\"unwrapped_context\":" << unwrapped_address
           << ",\"unwrap_same_context\":" << (unwrapped_address == health.probe_context)
           << ",\"same_entries\":[";
    constexpr std::array<std::size_t, 9> indices = {8, 12, 33, 41, 47, 67, 68, 69, 71};
    for (std::size_t i = 0; i < indices.size(); ++i)
        output << (i == 0 ? "" : ",") << (sdk_table[indices[i]] == probe_table[indices[i]]);
    output << ']';
}

unsigned int WINAPI observe_feature(ID3D11DeviceContext *, const void *, const void *, void *);

void install_feature_if_loaded()
{
    if (feature_installed)
        return;
    const HMODULE feature = GetModuleHandleW(L"nvngx_dlss.dll");
    if (feature == nullptr)
        return;
    std::scoped_lock lock(d3d11_native_diagnostic::installation_mutex);
    if (feature_installed)
        return;
    void *target = reinterpret_cast<void *>(GetProcAddress(feature, "NVSDK_NGX_D3D11_EvaluateFeature"));
    std::string error;
    void *trampoline = nullptr;
    if (!d3d11_native_diagnostic::checked(MH_CreateHook(target,
            reinterpret_cast<void *>(&observe_feature), &trampoline), "NGX feature MH_CreateHook", error))
    { OutputDebugStringA(error.c_str()); return; }
    original_feature = reinterpret_cast<evaluate_fn>(trampoline);
    if (!d3d11_native_diagnostic::checked(MH_QueueEnableHook(target), "NGX feature MH_QueueEnableHook", error) ||
        !d3d11_native_diagnostic::apply(error))
    { OutputDebugStringA(error.c_str()); return; }
    feature_installed = true;
}

unsigned int observe(const char *layer, evaluate_fn original, std::atomic<std::uint64_t> &calls,
    ID3D11DeviceContext *context, const void *handle, const void *parameters, void *callback)
{
    const auto call = ++calls;
    auto probe = diagnostic_probe.load(std::memory_order_acquire);
    const bool record = probe != nullptr &&
        (call == 1 || probe->status().state == d3d11_probe_state::recording);
    const auto before = record ? probe->health(context) : d3d11_probe_health{};
    // Do not use entry_route here: treating an entire SDK evaluation as one
    // nested D3D11 API call would incorrectly suppress every inner API event.
    const unsigned int result = original(context, handle, parameters, callback);
    if (record)
    {
        const auto after = probe->health(context);
        std::ostringstream output;
        output << "{\"layer\":\"" << layer << "\",\"call\":" << call
               << ",\"result\":" << result << ",\"same_context\":" << after.same_context
               << ",\"context\":" << reinterpret_cast<std::uintptr_t>(context)
               << ",\"observer_before\":" << before.hook_entries
               << ",\"observer_after\":" << after.hook_entries
               << ",\"capture_before\":" << before.capture_hook_entries
               << ",\"capture_after\":" << after.capture_hook_entries
               << ",\"accepted_before\":" << before.capture_hook_accepted
               << ",\"accepted_after\":" << after.capture_hook_accepted;
        write_context_identity(output, context, after);
        output << "}\n";
        const HANDLE file = CreateFileW(report_path.c_str(), FILE_APPEND_DATA,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            OutputDebugStringA("Twmn SDK diagnostic CreateFileW failed.\n");
        else
        {
            const auto text = output.str(); // JSON is UTF-8 ASCII, no BOM.
            if (!write_all(file, text.data(), text.size()))
                OutputDebugStringA("Twmn SDK diagnostic WriteFile failed.\n");
            CloseHandle(file);
        }
    }
    return result;
}

unsigned int WINAPI observe_driver(ID3D11DeviceContext *context, const void *handle,
    const void *parameters, void *callback)
{
    install_feature_if_loaded();
    return observe("driver", original_driver, driver_calls, context, handle, parameters, callback);
}

unsigned int WINAPI observe_feature(ID3D11DeviceContext *context, const void *handle,
    const void *parameters, void *callback)
{
    return observe("feature", original_feature, feature_calls, context, handle, parameters, callback);
}
} // namespace

bool start_d3d11_sdk_evaluation_diagnostic(d3d11_action_probe *probe,
    const wchar_t *directory, std::string &error)
{
    std::scoped_lock lock(d3d11_native_diagnostic::installation_mutex);
    if (diagnostic_probe.load() == nullptr)
    {
        const HMODULE driver = GetModuleHandleW(L"_nvngx.dll");
        if (driver == nullptr)
        { error = "NGX driver module is unavailable for the requested diagnostic."; return false; }
        void *target = reinterpret_cast<void *>(GetProcAddress(driver, "NVSDK_NGX_D3D11_EvaluateFeature"));
        void *trampoline = nullptr;
        if (!d3d11_native_diagnostic::checked(MH_CreateHook(target,
                reinterpret_cast<void *>(&observe_driver), &trampoline), "NGX driver MH_CreateHook", error))
            return false;
        original_driver = reinterpret_cast<evaluate_fn>(trampoline);
        if (!d3d11_native_diagnostic::checked(MH_QueueEnableHook(target), "NGX driver MH_QueueEnableHook", error) ||
            !d3d11_native_diagnostic::apply(error))
            return false;
    }
    report_path = std::wstring(directory) + L"Twinmeleon.D3D11.SDK-Diagnostic." +
        std::to_wstring(GetCurrentProcessId()) + L".jsonl";
    diagnostic_probe.store(probe, std::memory_order_release);
    return true;
}

void stop_d3d11_sdk_evaluation_diagnostic(d3d11_action_probe *probe) noexcept
{
    diagnostic_probe.compare_exchange_strong(probe, nullptr, std::memory_order_acq_rel);
    feature_installed = false;
    driver_calls = feature_calls = 0;
}
} // namespace twinmeleon
