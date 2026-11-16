#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../discovery/jitter_constant_locator.hpp"
#include <Windows.h>
#include <future>
#include <memory>
#include <string>
#include <utility>

namespace twinmeleon
{
// One controller/locator format for both executors. API objects, command
// submission and completion tests deliberately do not enter this class.
class jitter_calibration
{
public:
    struct locator_limits
    {
        std::uint32_t stages = 6, slots = 14, range_alignment = 16, maximum_bytes = 65536;
    };
    explicit jitter_calibration(std::string api, locator_limits limits)
        : api_(std::move(api)), limits_(limits) {}
    bool busy() const noexcept;
    bool enabled() const noexcept { return enabled_; }
    void set_enabled(bool value);
    const std::string &status() const noexcept
    {
        static const std::string disabled="Constant jitter disabled: no sampling or compensation.";
        return enabled_?status_:disabled;
    }
    const jitter_constant_rule *rule() const noexcept { return enabled_ && phase_ == phase::ready ? &rule_ : nullptr; }
    void save_for_preset(const std::wstring &path)
    {
        sidecar_ = path + L".jitter.ini";
        if (automatic_attempted_ && !busy() && phase_ != phase::failed) save_rule();
    }

protected:
    enum class phase { idle, sampling, analysing, scoring, retiring, saving, ready, failed };
    bool wants_observations() const noexcept
    { return enabled_ && (phase_==phase::sampling || phase_==phase::scoring || phase_==phase::ready); }
    void queue_discovery(std::uint32_t width, std::uint32_t height);
    void queue_finish(std::span<const jitter_temporal_score> scores);
    void poll_calibration();
    void reset_calibration(const std::wstring &path);
    bool arm_calibration();
    void discover_candidates(std::uint32_t width, std::uint32_t height);
    void finish_calibration(std::span<const jitter_temporal_score> scores);
    void fail(const char *step, HRESULT error = E_FAIL);
    bool save_rule();
    bool save_constant_report();
    void load_rule();

    std::array<std::vector<std::byte>, 3> snapshots_;
    std::array<std::uint64_t, 3> sample_frames_ = {};
    std::vector<jitter_constant_binding> bindings_;
    std::vector<jitter_constant_candidate> candidates_;
    jitter_constant_rule rule_;
    std::wstring sidecar_;
    std::string status_ = "Constant jitter: not calibrated; zero compensation.";
    phase phase_ = phase::idle;
    std::uint32_t packed_bytes_ = 0, sample_count_ = 0, scored_frames_ = 0;
    std::uint32_t width_ = 0, height_ = 0;
    std::uint64_t snapshot_frame_ = 0, evaluated_frame_ = UINT64_MAX;
    bool snapshot_valid_ = false, previous_valid_ = false, result_valid_ = false;
    bool automatic_attempted_ = false, input_checkpoint_ = false;
    static constexpr std::uint32_t calibration_frames = 24;
private:
    struct async_task
    {
        std::uint64_t generation;
        std::future<std::unique_ptr<jitter_calibration>> result;
    };
    std::unique_ptr<jitter_calibration> worker_copy();
    std::string api_;
    locator_limits limits_;
    bool enabled_=false;
    std::uint64_t work_generation_=0;
    // Keep cancelled futures until ready: destroying an unfinished std::async
    // future on disable/preset change would join and stall the render thread.
    // Destruction at runtime shutdown joins before addon code can unload.
    std::vector<async_task> work_;
};
}
