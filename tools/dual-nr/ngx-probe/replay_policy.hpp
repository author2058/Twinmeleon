#pragma once
#include <stdexcept>
#include <string_view>

namespace ngx_replay {
enum class Policy { automatic, always, never };
inline const char* Name(Policy value) {
    switch(value) {
    case Policy::automatic:return "auto";
    case Policy::always:return "always";
    case Policy::never:return "never";
    }
    throw std::runtime_error("Invalid NGX replay policy");
}
inline Policy Parse(std::string_view value) {
    if(value.empty() || value=="auto")return Policy::automatic;
    if(value=="always")return Policy::always;
    if(value=="never")return Policy::never;
    throw std::runtime_error("Unknown NGX replay policy: expected auto, always or never");
}
// This controls only our simulated game caller, never the original game or
// requests issued by a plugin. This is the owner-based gate; a normal optional
// creation rejection is tracked per source feature by replay_failure.hpp.
inline bool Enabled(Policy value,bool observed_scene_owner) {
    return value==Policy::always || (value==Policy::automatic && !observed_scene_owner);
}
}
