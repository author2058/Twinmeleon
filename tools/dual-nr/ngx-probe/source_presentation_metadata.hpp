#pragma once
#include <d3d12.h>
#include <reshade_api.hpp>
#include <map>

namespace ngx_source {
// Value-only metadata guarded by observer's swapchain_mutex. ReShade getters
// can enter DXGI/device locks, so collect their results before taking that lock.
struct PresentationMetadata {
    struct Swapchain {
        std::uint64_t native=0;
        D3D12_RESOURCE_DESC description{};
    };
    struct Runtime {
        std::uint64_t native=0,queue=0;
        void* window=nullptr;
        reshade::api::device_api api{};
    };
    std::map<reshade::api::swapchain*,Swapchain> swapchains;
    std::map<reshade::api::effect_runtime*,Runtime> runtimes;

    bool Matches(reshade::api::swapchain* swapchain,std::uint64_t native) const {
        const auto found=swapchains.find(swapchain);
        return found!=swapchains.end() && found->second.native==native;
    }
    reshade::api::effect_runtime* RuntimeFor(reshade::api::swapchain* swapchain) const {
        const auto found=swapchains.find(swapchain);
        if(found!=swapchains.end())for(const auto& [runtime,identity]:runtimes)
            if(identity.native==found->second.native)return runtime;
        return nullptr;
    }
    reshade::api::effect_runtime* RuntimeFor(void* window,reshade::api::device_api api) const {
        for(const auto& [runtime,identity]:runtimes)
            if(identity.window==window && identity.api==api)return runtime;
        return nullptr;
    }
    D3D12_RESOURCE_DESC Description(void* window,std::uint64_t queue) const {
        for(const auto& [runtime,identity]:runtimes) {
            (void)runtime;
            if(window ? identity.window!=window : identity.queue!=queue)continue;
            for(const auto& [swapchain,presentation]:swapchains) {
                (void)swapchain;
                if(presentation.native==identity.native)return presentation.description;
            }
        }
        return {};
    }
};
}
