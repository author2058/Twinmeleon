#pragma once
// Isolated Sample lifecycle fixture. No new scene, device, helper or plugin-private API.
#include "DeviceManagerOverride/DeviceManagerOverride.h"
#include "display_control.hpp"
#include <donut/core/log.h>
#include <stdexcept>

namespace input_probe {
class WindowRebuildFixture final : public DeviceManagerOverride_DX12 {
    bool rebuilt = false;
public:
    void InstallExercise() {
        wchar_t enabled[2]{};
        if (!GetEnvironmentVariableW(L"TWINMELEON_DUAL_NR_EXERCISE_WINDOW", enabled, 2) || enabled[0] != L'1') return;
        const auto previous = m_callbacks.beforeFrame;
        m_callbacks.beforeFrame = [this, previous](donut::app::DeviceManager& manager, uint32_t frame) {
            if (previous) previous(manager, frame);
            if (rebuilt) return;
            const auto module = GetModuleHandleW(L"Twinmeleon.InputProducer.asi");
            const auto query = module ? reinterpret_cast<QueryDisplay>(GetProcAddress(module, "TwinmeleonDualNrQueryDisplay")) : nullptr;
            DisplayControl state;
            wchar_t scripted[2]{};
            const bool input_fixture = GetEnvironmentVariableW(L"TWINMELEON_DUAL_NR_EXERCISE_INPUT", scripted, 2) && scripted[0] == L'1';
            if (!query || !query(&state) || state.input_sequence < (input_fixture ? 12u : 3u)) return;
            Rebuild(state.input_sequence);
            rebuilt = true;
        };
    }
private:
    void Rebuild(unsigned sequence) {
        if (m_DeviceParams.startFullscreen) throw std::runtime_error("Window fixture requires windowed Sample");
        if (!GetDevice()->waitForIdle()) throw std::runtime_error("Window fixture source GPU retirement failed");
        const auto old_window = m_Window;
        const auto old_hwnd = glfwGetWin32Window(old_window);
        const auto device_identity = GetDevice();
        int width = 0, height = 0, x = 0, y = 0;
        glfwGetWindowSize(old_window, &width, &height);
        glfwGetWindowPos(old_window, &x, &y);
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_FALSE); // width/height already describe this window, including desktop scale.
        glfwWindowHint(GLFW_DECORATED, glfwGetWindowAttrib(old_window, GLFW_DECORATED));
        glfwWindowHint(GLFW_RESIZABLE, glfwGetWindowAttrib(old_window, GLFW_RESIZABLE));
        const auto replacement = glfwCreateWindow(width, height, GetWindowTitle(), nullptr, nullptr);
        if (!replacement) throw std::runtime_error("Window fixture replacement creation failed");
        const auto new_hwnd = glfwGetWin32Window(replacement);
        if (!new_hwnd || new_hwnd == old_hwnd) throw std::runtime_error("Window fixture did not create a new HWND");
        glfwSetWindowPos(replacement, x, y);
        int fb_width = 0, fb_height = 0;
        glfwGetFramebufferSize(replacement, &fb_width, &fb_height);
        if (fb_width != static_cast<int>(m_DeviceParams.backBufferWidth) || fb_height != static_cast<int>(m_DeviceParams.backBufferHeight))
            throw std::runtime_error("Window fixture unexpectedly changed render dimensions");
        glfwSetWindowUserPointer(replacement, this);
#define TRANSFER_CALLBACK(name) name(replacement, name(old_window, nullptr))
        TRANSFER_CALLBACK(glfwSetWindowPosCallback);
        TRANSFER_CALLBACK(glfwSetWindowCloseCallback);
        TRANSFER_CALLBACK(glfwSetWindowRefreshCallback);
        TRANSFER_CALLBACK(glfwSetWindowFocusCallback);
        TRANSFER_CALLBACK(glfwSetWindowIconifyCallback);
        TRANSFER_CALLBACK(glfwSetKeyCallback);
        TRANSFER_CALLBACK(glfwSetCharModsCallback);
        TRANSFER_CALLBACK(glfwSetCursorPosCallback);
        TRANSFER_CALLBACK(glfwSetMouseButtonCallback);
        TRANSFER_CALLBACK(glfwSetScrollCallback);
#undef TRANSFER_CALLBACK
        BackBufferResizing();
        ReleaseRenderTargets();
        if (FAILED(m_SwapChain->SetFullscreenState(false, nullptr))) throw std::runtime_error("Window fixture old swap chain retirement failed");
        m_SwapChain = nullptr;
        m_Window = replacement;
        m_hWnd = new_hwnd;
        nvrhi::RefCountPtr<IDXGISwapChain1> swap_chain;
        if (FAILED(m_DxgiFactory2->CreateSwapChainForHwnd(m_GraphicsQueue, m_hWnd, &m_SwapChainDesc, &m_FullScreenDesc, nullptr, &swap_chain)) ||
            FAILED(swap_chain->QueryInterface(IID_PPV_ARGS(&m_SwapChain))) ||
            FAILED(m_DxgiFactory2->MakeWindowAssociation(m_hWnd, DXGI_MWA_NO_ALT_ENTER)) || !CreateRenderTargets())
            throw std::runtime_error("Window fixture replacement swap chain creation failed");
        BackBufferResized();
        // Only the replacement becomes visible; the same render passes/scene remain registered.
        glfwHideWindow(old_window);
        glfwDestroyWindow(old_window); // WM_NCDESTROY retires the producer input subclass.
        glfwShowWindow(replacement);
        glfwFocusWindow(replacement);
        if (GetDevice() != device_identity || IsWindow(old_hwnd) || !IsWindowVisible(new_hwnd))
            throw std::runtime_error("Window fixture lifecycle identity/visibility failed");
        donut::log::info("dual_nr_window_rebuilt input_sequence=%u old_hwnd=%llu new_hwnd=%llu device=%llu width=%d height=%d device_unchanged=1 old_destroyed=1 new_visible=1 scene_instances=1\n",
            sequence, reinterpret_cast<unsigned long long>(old_hwnd), reinterpret_cast<unsigned long long>(new_hwnd),
            reinterpret_cast<unsigned long long>(device_identity), fb_width, fb_height);
    }
};
}
