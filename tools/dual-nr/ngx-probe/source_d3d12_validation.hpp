#pragma once
#include <windows.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <wrl/client.h>
#include <atomic>
#include <map>
#include <mutex>
#include <set>

// Explicit local API-validation runs only. The launcher enables the layer
// before device creation; enabling it here would remove an existing device.
namespace ngx_source_validation {
using Sink = void (*)(D3D12_MESSAGE_SEVERITY, D3D12_MESSAGE_ID, const char *);
inline std::atomic<Sink> sink = nullptr;
inline std::mutex mutex;
inline std::map<ID3D12Device *, DWORD> callbacks;
inline std::mutex message_mutex;
inline std::set<std::pair<D3D12_MESSAGE_SEVERITY,D3D12_MESSAGE_ID>> seen;
inline void CALLBACK Message(D3D12_MESSAGE_CATEGORY, D3D12_MESSAGE_SEVERITY severity,
    D3D12_MESSAGE_ID id, LPCSTR description, void *) {
    if (severity > D3D12_MESSAGE_SEVERITY_WARNING) return;
    { std::scoped_lock lock(message_mutex); if (!seen.emplace(severity,id).second) return; }
    if (const auto output = sink.load()) output(severity, id, description);
}
inline bool Enabled() {
    wchar_t value[2]{};
    return GetEnvironmentVariableW(L"TWINMELEON_D3D12_VALIDATION", value, 2) == 1 && value[0] == L'1';
}
inline HRESULT Install(ID3D12Device *device, Sink output) {
    if (!Enabled()) return S_FALSE;
    std::scoped_lock lock(mutex);
    if (callbacks.contains(device)) return S_FALSE;
    Microsoft::WRL::ComPtr<ID3D12InfoQueue1> queue;
    const auto query = device->QueryInterface(IID_PPV_ARGS(&queue));
    if (FAILED(query)) return query;
    sink = output;
    DWORD cookie = 0;
    const auto result = queue->RegisterMessageCallback(Message,
        D3D12_MESSAGE_CALLBACK_IGNORE_FILTERS, nullptr, &cookie);
    if (SUCCEEDED(result)) callbacks.emplace(device, cookie);
    return result;
}
inline void Remove(ID3D12Device *device) {
    std::scoped_lock lock(mutex);
    const auto found = callbacks.find(device);
    if (found == callbacks.end()) return;
    Microsoft::WRL::ComPtr<ID3D12InfoQueue1> queue;
    if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&queue)))) queue->UnregisterMessageCallback(found->second);
    callbacks.erase(found);
}
}
