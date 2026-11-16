#pragma once

#include "generated_preset_file.hpp"
#include "../../discovery/generated_preset.hpp"

#include <chrono>
#include <cstdint>
#include <future>
#include <new>
#include <string>
#include <system_error>
#include <utility>

namespace twinmeleon
{
// Only capture arming, preset parsing and GPU pairing belong to an API backend.
// OFF/ON bookkeeping, background generation and user confirmation do not.
class generated_preset_workflow
{
public:
    using generator = preset_generation_result (*)(const std::wstring &,
        std::uint64_t, std::uint64_t);

    void capture_requested(bool on, std::uint64_t sweep)
    {
        (on ? on_sweep_ : off_sweep_) = sweep;
        (on ? on_ready_ : off_ready_) = false;
        generated_ = {};
        preview_index_ = SIZE_MAX;
        preview_failures_.clear();
        set_status("Capture in progress; keep the effect state unchanged.",false);
    }

    void capture_completed(bool on, std::uint64_t sweep) noexcept
    {
        if (sweep == (on ? on_sweep_ : off_sweep_))
            (on ? on_ready_ : off_ready_) = true;
    }

    bool begin_generation(const std::wstring &directory, generator generate, bool capture_busy)
    {
        if (!off_ready_ || !on_ready_ || generation_running_ || capture_busy)
        {
            set_status("Complete one OFF and one ON capture before generating.");
            return false;
        }
        generated_ = {};
        preview_index_ = SIZE_MAX;
        preview_failures_.clear();
        const std::uint64_t off = off_sweep_;
        const std::uint64_t on = on_sweep_;
        try
        {
            generation_future_ = std::async(std::launch::async,
                [directory, off, on, generate]() {
                    try { return generate(directory, off, on); }
                    catch (const std::bad_alloc &)
                    {
                        preset_generation_result result;
                        result.error = "Preset generation exhausted available memory.";
                        return result;
                    }
                });
        }
        catch (const std::system_error &error)
        {
            set_status(std::string("Could not start preset generation: ") + error.what());
            return false;
        }
        generation_running_ = true;
        set_status("Analyzing captured lists in the background...",false);
        return true;
    }

    template <typename Preview>
    void poll_generation(Preview &&preview, bool auto_preview = true)
    {
        if (!generation_running_ ||
            generation_future_.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
            return;
        generation_running_ = false;
        generated_ = generation_future_.get();
        set_status(generated_.error.empty()
            ? "Candidates generated. Preview one in the live scene, then confirm and save."
            : generated_.error,!generated_.error.empty());
        if (!generated_.error.empty())
            return;
        if (!auto_preview)
            return;
        for (std::size_t index = 0; index < generated_.candidates.size(); ++index)
            if (preview(index))
                break;
        if (preview_index_ == SIZE_MAX)
            set_status("No generated candidate could be activated. See activation failures below.");
    }

    template <typename Activate>
    bool preview(std::size_t index, std::uint64_t pair_serial, Activate &&activate)
    {
        if (generation_running_ || index >= generated_.candidates.size())
            return false;
        const auto [loaded, failure] = activate(generated_.candidates[index].program);
        if (!loaded)
        {
            set_status("Candidate could not be activated (reason " +
                std::to_string(failure) + "). Current preset remains active.");
            preview_failures_ += "Candidate " + std::to_string(index + 1) +
                ": " + workflow_status_ + "\n";
            return false;
        }
        preview_index_ = index;
        preview_pair_baseline_ = pair_serial;
        set_status("Preview active. Confirm the real Full A, Full B and Wipe images before saving.",false);
        return true;
    }

    bool preview_ready(std::uint64_t pair_serial) const noexcept
    {
        return preview_index_ < generated_.candidates.size() &&
            pair_serial > preview_pair_baseline_;
    }

    bool save(const std::wstring &directory, const std::string &filename_utf8,
        std::uint64_t pair_serial, std::wstring &saved_path)
    {
        if(!ready_to_save(pair_serial))return false;
        set_status(write_confirmed_preset(directory, filename_utf8,
            generated_.candidates[preview_index_].program, saved_path));
        if (!workflow_status_.empty())
            return false;
        set_status("Confirmed preset saved. Import it to use it after restarting the game.",false);
        return true;
    }

    bool save_to(const std::wstring &path,std::uint64_t pair_serial,
        std::wstring &saved_path,bool overwrite=false)
    {
        if(!ready_to_save(pair_serial))return false;
        set_status(write_confirmed_preset_to(path,generated_.candidates[preview_index_].program,saved_path,overwrite));
        if(!workflow_status_.empty())return false;
        set_status("Confirmed preset saved.",false);
        return true;
    }

    void imported(const char *message)
    {
        preview_index_ = SIZE_MAX;
        set_status(message,false);
    }

    void set_status(std::string message,bool warning=true) { workflow_status_ = std::move(message);status_warning_=warning; }

    bool generation_running() const noexcept { return generation_running_; }
    const preset_generation_result &generated() const noexcept { return generated_; }
    std::size_t preview_index() const noexcept { return preview_index_; }
    const std::string &status() const noexcept { return workflow_status_; }
    bool status_warning() const noexcept { return status_warning_; }
    const std::string &preview_failures() const noexcept { return preview_failures_; }

private:
    bool ready_to_save(std::uint64_t pair_serial) {
        if(preview_index_>=generated_.candidates.size()) {
            if(workflow_status_.empty())set_status("No generated preview is active; saving is unavailable.");
            status_warning_=true;
            return false;
        }
        if(!preview_ready(pair_serial)) {set_status("Wait for a live A/B pair from this preview before confirming.");return false;}
        return true;
    }
    std::uint64_t off_sweep_ = 0;
    std::uint64_t on_sweep_ = 0;
    bool off_ready_ = false;
    bool on_ready_ = false;
    bool generation_running_ = false;
    std::future<preset_generation_result> generation_future_;
    preset_generation_result generated_;
    std::size_t preview_index_ = SIZE_MAX;
    std::uint64_t preview_pair_baseline_ = 0;
    std::string workflow_status_;
    bool status_warning_=false;
    std::string preview_failures_;
};
} // namespace twinmeleon
