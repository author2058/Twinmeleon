#pragma once

#include <d3d11on12.h>
#include <d3d12.h>
#include <reshade.hpp>
#include <wrl/client.h>

#include <utility>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace twinmeleon
{
// Submit ReShade's pending D3D12 work before borrowing its presentation surface
// through D3D11On12. The wrapper is acquired only within one callback.
class d3d12_reshade_bridge
{
public:
    bool initialize(reshade::api::device *device, reshade::api::command_queue *queue) noexcept;
    ID3D11Device *device11() const noexcept { return device11_.Get(); }
    ID3D11DeviceContext *context11() const noexcept { return context11_.Get(); }
    static bool inside_borrow_on_this_thread() noexcept { return inside_borrow_; }

    class internal_command_scope
    {
    public:
        explicit internal_command_scope(bool enabled = true) noexcept
            : enabled_(enabled), previous_(inside_borrow_)
        {
            if (enabled_)
                inside_borrow_ = true;
        }
        ~internal_command_scope()
        {
            if (enabled_)
                inside_borrow_ = previous_;
        }
        internal_command_scope(const internal_command_scope &) = delete;
        internal_command_scope &operator=(const internal_command_scope &) = delete;

    private:
        bool enabled_;
        bool previous_;
    };

    template <typename Callback>
    bool with_back_buffer(reshade::api::command_queue *queue, reshade::api::resource resource,
        Callback &&callback)
    {
        if (queue == nullptr || queue != queue_ || on12_ == nullptr || resource.handle == 0)
            return false;
        internal_command_scope callback_scope;
        // ReShade's D3D12 immediate list is deferred. Without this submission,
        // an "after effects" copy could run before the effects themselves.
        queue->flush_immediate_command_list();
        auto *native = reinterpret_cast<ID3D12Resource *>(resource.handle);
        D3D11_RESOURCE_FLAGS flags = {};
        flags.BindFlags = D3D11_BIND_RENDER_TARGET;
        Microsoft::WRL::ComPtr<ID3D11Resource> wrapped;
        if (FAILED(on12_->CreateWrappedResource(native, &flags,
                D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_PRESENT,
                IID_PPV_ARGS(&wrapped))))
            return false;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        if (FAILED(wrapped.As(&texture)))
            return false;

        ID3D11Resource *resources[] = { wrapped.Get() };
        on12_->AcquireWrappedResources(resources, 1);
        struct release_guard
        {
            ID3D11On12Device *on12;
            ID3D11DeviceContext *context;
            ID3D11Resource *resource;
            ~release_guard()
            {
                on12->ReleaseWrappedResources(&resource, 1);
                context->Flush();
            }
        } guard { on12_.Get(), context11_.Get(), wrapped.Get() };
        return std::forward<Callback>(callback)(context11_.Get(), texture.Get());
    }

    template <typename Callback>
    bool with_overlay_views(reshade::api::device *device,
        const std::vector<std::uint64_t> &texture_ids, std::string &failure,
        Callback &&callback)
    {
        if (device == nullptr || on12_ == nullptr || texture_ids.empty())
        {
            failure = "D3D12 overlay device or managed texture IDs unavailable";
            return false;
        }
        internal_command_scope callback_scope;

        struct wrapped_view
        {
            Microsoft::WRL::ComPtr<ID3D11Resource> resource;
            Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
        };
        std::vector<wrapped_view> views;
        std::vector<ID3D11Resource *> resources;
        std::unordered_map<std::uint64_t, ID3D11ShaderResourceView *> lookup;
        views.reserve(texture_ids.size());
        resources.reserve(texture_ids.size());
        lookup.reserve(texture_ids.size());
        for (const std::uint64_t id : texture_ids)
        {
            const reshade::api::resource resource = device->get_resource_from_view({ id });
            if (resource.handle == 0)
            {
                failure = "ReShade overlay texture view has no D3D12 resource";
                return false;
            }
            auto *native = reinterpret_cast<ID3D12Resource *>(resource.handle);
            const D3D11_RESOURCE_FLAGS flags = { D3D11_BIND_SHADER_RESOURCE, 0, 0, 0 };
            constexpr auto shader_resource_state = static_cast<D3D12_RESOURCE_STATES>(
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            wrapped_view entry;
            const HRESULT wrap_result = on12_->CreateWrappedResource(native, &flags,
                shader_resource_state, shader_resource_state, IID_PPV_ARGS(&entry.resource));
            if (FAILED(wrap_result))
            {
                failure = "D3D11On12 CreateWrappedResource failed: " +
                    std::to_string(static_cast<unsigned int>(wrap_result));
                return false;
            }
            const HRESULT view_result = device11_->CreateShaderResourceView(
                entry.resource.Get(), nullptr, &entry.view);
            if (FAILED(view_result))
            {
                failure = "D3D11 CreateShaderResourceView failed: " +
                    std::to_string(static_cast<unsigned int>(view_result));
                return false;
            }
            lookup.emplace(id, entry.view.Get());
            resources.push_back(entry.resource.Get());
            views.push_back(std::move(entry));
        }

        on12_->AcquireWrappedResources(resources.data(), static_cast<UINT>(resources.size()));
        struct release_guard
        {
            ID3D11On12Device *on12;
            ID3D11DeviceContext *context;
            ID3D11Resource **resources;
            UINT count;
            ~release_guard()
            {
                on12->ReleaseWrappedResources(resources, count);
                context->Flush();
            }
        } guard { on12_.Get(), context11_.Get(), resources.data(), static_cast<UINT>(resources.size()) };
        return std::forward<Callback>(callback)(lookup);
    }

private:
    inline static thread_local bool inside_borrow_ = false;
    reshade::api::command_queue *queue_ = nullptr;
    Microsoft::WRL::ComPtr<ID3D11Device> device11_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context11_;
    Microsoft::WRL::ComPtr<ID3D11On12Device> on12_;
};
} // namespace twinmeleon
