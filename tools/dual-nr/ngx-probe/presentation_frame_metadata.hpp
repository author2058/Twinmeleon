#pragma once
#include "pair_display.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace ngx_presentation_frame {
struct Frame {
    std::uint64_t sequence=0,source=0;
    ngx_source::DisplaySettings display;
    bool early=false;
};
struct Release {
    std::uint64_t generation=0,queue=0,value=0;
    Frame frame;
};
struct Buffer {
    bool active=true;
    std::optional<Frame> pending,presented;
};
using Target=std::shared_ptr<Buffer>;

// Queue submissions select content versions; Present seals the actual buffer.
// This mutex never spans driver calls, host/GPU waits or lifecycle retirement.
class Frames {
    std::atomic<bool> enabled_{false};
    std::atomic<bool> early_enabled_{false};
    mutable std::mutex mutex_;
    std::uint64_t generation_=0;
    std::map<std::uint64_t,Frame> queues_;
    std::map<std::uint64_t,Target> buffers_;
    std::map<std::uint64_t,Target> runtimes_;
public:
    bool enabled() const{return enabled_.load(std::memory_order_relaxed);}
    bool observes_handoffs() const{return early_enabled_.load(std::memory_order_relaxed);}
    void track(std::uint64_t resource) {
        std::scoped_lock lock(mutex_);
        if(!buffers_.contains(resource))buffers_.emplace(resource,std::make_shared<Buffer>());
    }
    Target target(std::uint64_t resource) const {
        if(!enabled())return nullptr;
        std::scoped_lock lock(mutex_);
        const auto found=buffers_.find(resource);
        return found==buffers_.end()?nullptr:found->second;
    }
    void forget(std::uint64_t resource) {
        std::scoped_lock lock(mutex_);
        if(const auto found=buffers_.find(resource);found!=buffers_.end()) {
            found->second->active=false;buffers_.erase(found);
        }
    }
    void reset() {
        std::scoped_lock lock(mutex_);queues_.clear();
        ++generation_;
        early_enabled_.store(false,std::memory_order_relaxed);
        enabled_.store(false,std::memory_order_relaxed);
        for(auto& [resource,buffer]:buffers_){(void)resource;buffer->pending.reset();buffer->presented.reset();}
    }
    void publish(std::uint64_t queue,Frame frame,std::uint64_t direct_target=0) {
        std::scoped_lock lock(mutex_);queues_[queue]=frame;
        if(frame.early)early_enabled_.store(true,std::memory_order_relaxed);
        enabled_.store(true,std::memory_order_relaxed);
        if(const auto found=buffers_.find(direct_target);found!=buffers_.end()) {
            // A late comparison writes the presentation surface itself.
            found->second->pending=frame;found->second->presented=frame;
        }
    }
    std::optional<Release> release(std::uint64_t queue,std::uint64_t value) const {
        if(!observes_handoffs())return std::nullopt;
        std::scoped_lock lock(mutex_);
        const auto found=queues_.find(queue);
        if(found==queues_.end() || !found->second.early)return std::nullopt;
        return Release{generation_,queue,value,found->second};
    }
    bool acquire(std::uint64_t queue,std::uint64_t value,const Release& signal) {
        if(queue==signal.queue || value!=signal.value)return false;
        std::scoped_lock lock(mutex_);
        if(signal.generation!=generation_)return false;
        auto& frame=queues_[queue];
        if(frame.sequence>=signal.frame.sequence)return false;
        frame=signal.frame;
        frame.early=false; // This queue did not write the early comparison.
        return true;
    }
    void submitted(std::uint64_t queue,const std::vector<Target>& targets) {
        if(targets.empty())return;
        std::scoped_lock lock(mutex_);
        const auto frame=queues_.find(queue);if(frame==queues_.end())return;
        for(const auto& target:targets)if(target->active)target->pending=frame->second;
    }
    void seal(std::uint64_t resource,std::uint64_t runtime=0) {
        std::scoped_lock lock(mutex_);
        if(const auto found=buffers_.find(resource);found!=buffers_.end()) {
            found->second->presented=found->second->pending;
            if(runtime)runtimes_[runtime]=found->second;
        }
    }
    std::optional<Frame> presented(std::uint64_t resource) const {
        std::scoped_lock lock(mutex_);
        const auto found=buffers_.find(resource);
        return found==buffers_.end()?std::nullopt:found->second->presented;
    }
    std::optional<Frame> presented_runtime(std::uint64_t runtime) const {
        std::scoped_lock lock(mutex_);
        const auto found=runtimes_.find(runtime);
        return found==runtimes_.end() || !found->second->active?std::nullopt:found->second->presented;
    }
    void forget_runtime(std::uint64_t runtime){std::scoped_lock lock(mutex_);runtimes_.erase(runtime);}
};
inline Frames frames;

struct Recording {
    std::vector<Target> writes;
    std::uint64_t bound_version=0;
    void reset(){writes.clear();bound_version=0;}
    void write(const Target& target) {
        if(target && std::find(writes.begin(),writes.end(),target)==writes.end())writes.push_back(target);
    }
    void bound(const std::vector<Target>& targets,std::uint64_t version) {
        if(bound_version==version)return;
        for(const auto& target:targets)write(target);
        bound_version=version;
    }
    void merge(const Recording& other){if(this!=&other)for(const auto& target:other.writes)write(target);}
};
}
