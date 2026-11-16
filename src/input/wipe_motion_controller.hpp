#pragma once

namespace twinmeleon
{
struct wipe_input_frame
{
    bool left_down = false;
    bool left_pressed = false;
    bool right_down = false;
    bool right_pressed = false;
    bool left_key_down = false;
    bool right_key_down = false;
    float delta_seconds = 0.0F;
};

struct wipe_motion_result
{
    float position = 0.5F;
    bool changed = false;
    bool center_triggered = false;
    bool center_reached = false;
};

class wipe_motion_controller
{
public:
    float position() const noexcept;
    float acceleration_seconds() const noexcept;
    float maximum_speed_percent_per_second() const noexcept;
    bool active() const noexcept;

    void set_position(float position) noexcept;
    void set_acceleration_seconds(float seconds) noexcept;
    void set_maximum_speed_percent_per_second(float percent) noexcept;

    wipe_motion_result update(const wipe_input_frame &input) noexcept;

private:
    static float move_towards(float value, float target, float distance) noexcept;
    static constexpr double center_chord_window_seconds = 0.2;

    float position_ = 0.5F;
    float acceleration_seconds_ = 1.0F;
    float maximum_speed_percent_per_second_ = 50.0F;
    float held_seconds_ = 0.0F;
    int direction_ = 0;
    bool returning_to_center_ = false;
    bool chord_latched_ = false;
    double input_time_seconds_ = 0.0;
    double last_left_press_seconds_ = -1.0;
    double last_right_press_seconds_ = -1.0;
};
} // namespace twinmeleon
