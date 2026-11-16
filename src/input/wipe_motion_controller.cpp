#include "wipe_motion_controller.hpp"

#include <algorithm>
#include <cmath>

namespace twinmeleon
{
namespace
{
float acceleration_distance_factor(float held_seconds, float acceleration_seconds) noexcept
{
    if (acceleration_seconds <= 0.0F)
        return held_seconds;
    if (held_seconds < acceleration_seconds)
        return held_seconds * held_seconds / (2.0F * acceleration_seconds);
    return held_seconds - acceleration_seconds * 0.5F;
}
} // namespace

float wipe_motion_controller::position() const noexcept
{
    return position_;
}

float wipe_motion_controller::acceleration_seconds() const noexcept
{
    return acceleration_seconds_;
}

float wipe_motion_controller::maximum_speed_percent_per_second() const noexcept
{
    return maximum_speed_percent_per_second_;
}

bool wipe_motion_controller::active() const noexcept
{
    return direction_ != 0 || returning_to_center_;
}

void wipe_motion_controller::set_position(float position) noexcept
{
    position_ = std::clamp(position, 0.0F, 1.0F);
    held_seconds_ = 0.0F;
    direction_ = 0;
    returning_to_center_ = false;
}

void wipe_motion_controller::set_acceleration_seconds(float seconds) noexcept
{
    acceleration_seconds_ = std::clamp(seconds, 0.0F, 5.0F);
}

void wipe_motion_controller::set_maximum_speed_percent_per_second(float percent) noexcept
{
    maximum_speed_percent_per_second_ = std::clamp(percent, 1.0F, 500.0F);
}

wipe_motion_result wipe_motion_controller::update(const wipe_input_frame &input) noexcept
{
    wipe_motion_result result;
    result.position = position_;

    const float unbounded_delta_seconds = std::isfinite(input.delta_seconds) ? std::max(input.delta_seconds, 0.0F) : 0.0F;
    input_time_seconds_ += static_cast<double>(unbounded_delta_seconds);
    if (input.left_pressed)
        last_left_press_seconds_ = input_time_seconds_;
    if (input.right_pressed)
        last_right_press_seconds_ = input_time_seconds_;

    const bool both_down = input.left_down && input.right_down;
    const bool new_direction_press = input.left_pressed || input.right_pressed;
    const bool chord_interval_valid = last_left_press_seconds_ >= 0.0 && last_right_press_seconds_ >= 0.0 &&
        std::fabs(last_left_press_seconds_ - last_right_press_seconds_) < center_chord_window_seconds;

    if (chord_latched_)
    {
        if (!input.left_key_down && !input.right_key_down)
            chord_latched_ = false;
    }
    else if (both_down && new_direction_press && chord_interval_valid)
    {
        chord_latched_ = true;
        returning_to_center_ = true;
        direction_ = 0;
        held_seconds_ = 0.0F;
        result.center_triggered = true;
    }
    else
    {
        if (input.left_pressed && input.left_down && (!input.right_down || !chord_interval_valid))
        {
            direction_ = -1;
            held_seconds_ = 0.0F;
            returning_to_center_ = false;
        }
        else if (input.right_pressed && input.right_down && (!input.left_down || !chord_interval_valid))
        {
            direction_ = 1;
            held_seconds_ = 0.0F;
            returning_to_center_ = false;
        }

        if ((direction_ < 0 && !input.left_down) || (direction_ > 0 && !input.right_down))
        {
            direction_ = 0;
            held_seconds_ = 0.0F;
        }
    }

    const float previous_position = position_;
    const float maximum_speed = maximum_speed_percent_per_second_ / 100.0F;
    if (direction_ != 0 && !chord_latched_)
    {
        const float previous_held_seconds = held_seconds_;
        held_seconds_ += unbounded_delta_seconds;
        const float distance = maximum_speed * (
            acceleration_distance_factor(held_seconds_, acceleration_seconds_) -
            acceleration_distance_factor(previous_held_seconds, acceleration_seconds_));
        position_ = std::clamp(
            position_ + static_cast<float>(direction_) * distance,
            0.0F,
            1.0F);
    }
    else if (returning_to_center_)
    {
        position_ = move_towards(position_, 0.5F, maximum_speed * unbounded_delta_seconds);
        if (position_ == 0.5F)
        {
            returning_to_center_ = false;
            result.center_reached = true;
        }
    }

    result.position = position_;
    result.changed = position_ != previous_position;
    return result;
}

float wipe_motion_controller::move_towards(float value, float target, float distance) noexcept
{
    if (value < target)
        return std::min(value + distance, target);
    if (value > target)
        return std::max(value - distance, target);
    return target;
}
} // namespace twinmeleon
