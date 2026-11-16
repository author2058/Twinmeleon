#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <sstream>
#include <string>
#include "descriptor_table_probe.hpp"

namespace twinmeleon
{
// CPU wall time only, including lock/driver waits; not GPU timestamp duration.
// Hot observer paths sample one call in 64. No per-action logging or readback.
enum class runtime_cost_stage : unsigned { match, descriptor_lookup, descriptor_write,
    boundary_submit, present, overlay, final_present, count };
class runtime_cost_probe
{
    using clock = std::chrono::steady_clock;
    struct counter { std::atomic<unsigned long long> ns{0}, samples{0}, maximum{0}; };
    static inline std::array<counter, static_cast<unsigned>(runtime_cost_stage::count)> counters_;
    static inline thread_local std::array<unsigned, static_cast<unsigned>(runtime_cost_stage::count)> ticks_{};
    unsigned index_;
    bool sampled_;
    clock::time_point begin_;
public:
    explicit runtime_cost_probe(runtime_cost_stage stage, bool sparse = false) noexcept
        : index_(static_cast<unsigned>(stage)),
          sampled_(ngx_cost::Enabled() && (!sparse || (++ticks_[index_] & 63U) == 0))
    {
        if (sampled_) begin_ = clock::now();
    }
    ~runtime_cost_probe()
    {
        if (!sampled_) return;
        const auto ns = static_cast<unsigned long long>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - begin_).count());
        auto &c = counters_[index_];
        c.ns.fetch_add(ns, std::memory_order_relaxed);
        c.samples.fetch_add(1, std::memory_order_relaxed);
        auto previous = c.maximum.load(std::memory_order_relaxed);
        while (previous < ns && !c.maximum.compare_exchange_weak(previous, ns, std::memory_order_relaxed)) {}
    }
    // Called only under the addon states mutex. Counters span runtime instances.
    static std::string report(bool enabled, bool audience)
    {
        if (!ngx_cost::Enabled()) return {};
        static auto last = clock::now();
        const auto now = clock::now();
        const auto elapsed = std::chrono::duration<double>(now - last).count();
        if (elapsed < 5.0) return {};
        last = now;
        constexpr const char *names[] = {"match", "descriptor_lookup", "descriptor_write",
            "boundary_submit", "present", "overlay", "final_present"};
        std::ostringstream out;
        out << "CPU cost probe: seconds=" << elapsed << " enabled=" << enabled
            << " audience=" << audience << " (observer sampled 1/64; nested times are not additive)";
        for (unsigned i = 0; i < counters_.size(); ++i)
        {
            auto &c = counters_[i];
            const auto ns = c.ns.exchange(0, std::memory_order_relaxed);
            const auto count = c.samples.exchange(0, std::memory_order_relaxed);
            const auto maximum = c.maximum.exchange(0, std::memory_order_relaxed);
            out << " " << names[i] << "[n=" << count << ",sum_ms=" << ns / 1000000.0
                << ",max_ms=" << maximum / 1000000.0 << "]";
        }
        return out.str() + descriptor_table_probe::report();
    }
};
}
