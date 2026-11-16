#pragma once
#include <atomic>

namespace ngx_host {
// The game stream owns these identities across FG enable/disable and swapchain
// wrapper changes. A wrapper-local Present count is only a diagnostic counter.
class SourceFrameClock {
    std::atomic<unsigned> current_{0};
public:
    unsigned BeginLogicalFrame(){return current_.fetch_add(1,std::memory_order_relaxed)+1;}
    unsigned PhysicalFrame(bool already_owned){return already_owned?Current():BeginLogicalFrame();}
    unsigned Current() const{return current_.load(std::memory_order_relaxed);}
};
}
