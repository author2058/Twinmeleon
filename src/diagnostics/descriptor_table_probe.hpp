#pragma once
#include <array>
#include <atomic>
#include <mutex>
#include <sstream>
#include <chrono>
#include "dual_nr_cost_probe.hpp"

namespace twinmeleon
{
// Diagnostic samples only. No descriptor/resource ownership or matching changes.
class descriptor_table_probe
{
    struct bucket {
        std::atomic<unsigned long long> samples{0}, steps{0}, max_steps{0};
        std::array<std::atomic<unsigned long long>, 8> outcomes{};
    };
    static inline std::array<bucket, 4> data_;
    static inline thread_local std::array<unsigned, 4> ticks_{};
    static inline std::atomic<unsigned long long> live_{0}, tombstones_{0}, heaps_{0};
    static inline std::atomic<unsigned long long> capacity_{65536};
    static inline std::atomic<unsigned long long> lock_ns_{0}, lock_samples_{0}, lock_max_{0};
    unsigned kind_;
public:
    // kind: lookup, write, CPU heap lookup, GPU heap lookup.
    // outcome: hit/update, empty miss/insert, generation reject, unknown heap,
    // full scan, capacity reject, delete, zero-signature miss.
    bool sampled;
    unsigned long long steps = 0;
    unsigned outcome = 0;
    explicit descriptor_table_probe(unsigned kind) noexcept : kind_(kind),
        sampled(ngx_cost::Enabled() && (++ticks_[kind] & 63U) == 0) {}
    ~descriptor_table_probe() {
        if (!sampled) return;
        auto &b = data_[kind_];
        b.samples.fetch_add(1, std::memory_order_relaxed);
        b.steps.fetch_add(steps, std::memory_order_relaxed);
        b.outcomes[outcome].fetch_add(1, std::memory_order_relaxed);
        auto old = b.max_steps.load(std::memory_order_relaxed);
        while (old < steps && !b.max_steps.compare_exchange_weak(old, steps, std::memory_order_relaxed)) {}
    }
    static void occupancy(unsigned long long live, unsigned long long tombs, unsigned long long heaps,
        unsigned long long capacity) {
        if (!ngx_cost::Enabled()) return;
        live_.store(live, std::memory_order_relaxed);
        tombstones_.store(tombs, std::memory_order_relaxed);
        heaps_.store(heaps, std::memory_order_relaxed);
        capacity_.store(capacity, std::memory_order_relaxed);
    }
    class lock {
        std::unique_lock<std::mutex> held_;
    public:
        explicit lock(std::mutex &mutex) : held_(mutex, std::defer_lock) {
            static thread_local unsigned tick = 0;
            if (!ngx_cost::Enabled() || (++tick & 63U) != 0) { held_.lock(); return; }
            const auto start = std::chrono::steady_clock::now();
            held_.lock();
            const auto ns = static_cast<unsigned long long>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - start).count());
            lock_ns_.fetch_add(ns, std::memory_order_relaxed);
            lock_samples_.fetch_add(1, std::memory_order_relaxed);
            auto old = lock_max_.load(std::memory_order_relaxed);
            while (old < ns && !lock_max_.compare_exchange_weak(old, ns, std::memory_order_relaxed)) {}
        }
    };
    static std::string report() {
        std::ostringstream out;
        out << " descriptor_table[live=" << live_.load() << " tombs=" << tombstones_.load()
            << " buckets=" << capacity_.load() << " heaps=" << heaps_.load() << "/512]";
        constexpr const char *names[] = {"lookup", "write", "cpu_heap", "gpu_heap"};
        for (unsigned i=0; i<4; ++i) {
            auto &b=data_[i];
            out << " " << names[i] << "[n=" << b.samples.exchange(0)
                << " steps=" << b.steps.exchange(0) << " max=" << b.max_steps.exchange(0) << " outcomes=";
            for (auto &v:b.outcomes) out << v.exchange(0) << '/';
            out << ']';
        }
        out << " descriptor_lock[n=" << lock_samples_.exchange(0) << " sum_ms="
            << lock_ns_.exchange(0)/1000000.0 << " max_ms=" << lock_max_.exchange(0)/1000000.0 << ']';
        return out.str();
    }
};
}
