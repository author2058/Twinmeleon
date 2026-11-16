#pragma once
#include <Windows.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <unordered_map>

namespace twinmeleon
{
// Absolute overlay cursor ownership is independent of which input messages
// may pass to the game. Check the real foreground at the API boundary, so a
// focus change does not have to wait for another rendered overlay frame.
class panel_cursor_gate
{
public:
    void publish(const void *owner, HWND window)
    {
        std::scoped_lock lock(mutex_);
        if (window) {auto& value=windows_[owner];if(value.window!=window)value={window,nullptr};}
        else windows_.erase(owner);
        refresh_image_request();
    }
    void publish_image(const void* owner,HCURSOR image) {
        std::scoped_lock lock(mutex_);
        if(const auto found=windows_.find(owner);found!=windows_.end())found->second.image=image;
        refresh_image_request();
    }
    bool has_image_request() const noexcept {return image_requested_.load(std::memory_order_acquire);}
    template<class IsChild> HCURSOR image(HWND foreground,HCURSOR requested,IsChild is_child) {
        if(!requested || !foreground || !has_image_request())return requested;
        std::scoped_lock lock(mutex_);
        for(const auto& [owner,value]:windows_)if(value.image && (foreground==value.window || is_child(value.window,foreground)))return value.image;
        return requested;
    }

    template<class IsChild, class Forward>
    BOOL relocate(HWND foreground, IsChild is_child, Forward forward)
    {
        bool owned = false;
        if (foreground)
        {
            std::scoped_lock lock(mutex_);
            for (const auto &[owner, value] : windows_)
            {
                (void)owner;
                if (foreground == value.window || is_child(value.window, foreground))
                {
                    owned = true;
                    break;
                }
            }
        }
        if (!owned) return forward();
        suppressed_.fetch_add(1, std::memory_order_relaxed);
        return TRUE;
    }

    std::uint64_t suppressed() const noexcept
    {
        return suppressed_.load(std::memory_order_relaxed);
    }

private:
    struct entry {HWND window=nullptr;HCURSOR image=nullptr;};
    void refresh_image_request() {
        bool requested=false;for(const auto& [owner,value]:windows_)if(value.image){requested=true;break;}
        image_requested_.store(requested,std::memory_order_release);
    }
    std::mutex mutex_;
    std::unordered_map<const void *, entry> windows_;
    std::atomic<std::uint64_t> suppressed_{0};
    std::atomic<bool> image_requested_{false};
};
}
