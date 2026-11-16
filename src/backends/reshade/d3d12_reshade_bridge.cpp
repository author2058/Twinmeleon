#include "d3d12_reshade_bridge.hpp"

#include <iterator>

namespace twinmeleon
{
bool d3d12_reshade_bridge::initialize(
    reshade::api::device *device, reshade::api::command_queue *queue) noexcept
{
    if (device == nullptr || queue == nullptr ||
        device->get_api() != reshade::api::device_api::d3d12)
        return false;
    auto *native_device = reinterpret_cast<ID3D12Device *>(device->get_native());
    auto *native_queue = reinterpret_cast<ID3D12CommandQueue *>(queue->get_native());
    if (native_device == nullptr || native_queue == nullptr)
        return false;
    // ReShade 6.8.0 stores its D3D12Device proxy on the original device.
    // Passing get_native() directly skips ReShade's D3D11On12 proxy path and
    // re-enters its DXGI factory hooks from inside D3D11On12CreateDevice.
    constexpr GUID reshade_device_proxy_guid = {
        0x2523AFF4, 0x978B, 0x4939, { 0xBA, 0x16, 0x8E, 0xE8, 0x76, 0xA4, 0xCB, 0x2A }
    };
    ID3D12Device *borrowed_proxy = nullptr;
    UINT proxy_size = sizeof(borrowed_proxy);
    if (FAILED(native_device->GetPrivateData(reshade_device_proxy_guid, &proxy_size, &borrowed_proxy)) ||
        proxy_size != sizeof(borrowed_proxy) || borrowed_proxy == nullptr)
        return false;
    Microsoft::WRL::ComPtr<ID3D12Device> proxy_device;
    if (FAILED(borrowed_proxy->QueryInterface(IID_PPV_ARGS(&proxy_device))))
        return false;
    IUnknown *queues[] = { native_queue };
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    D3D_FEATURE_LEVEL selected = {};
    if (FAILED(D3D11On12CreateDevice(proxy_device.Get(), D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            levels, static_cast<UINT>(std::size(levels)), queues, 1, 0,
            &device11_, &context11_, &selected)) ||
        device11_ == nullptr || context11_ == nullptr ||
        FAILED(device11_.As(&on12_)))
        return false;
    queue_ = queue;
    return true;
}
} // namespace twinmeleon
