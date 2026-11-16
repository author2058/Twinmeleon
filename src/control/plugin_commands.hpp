#pragma once
#include "command.hpp"
#include "../compositor/compositor_types.hpp"
#include <reshade.hpp>

namespace twinmeleon::control {
struct plugin_snapshot {std::string json;bool changing=false,failed=false;display_mode mode=display_mode::wipe;unsigned pair=0;float wipe=0.5F;};
plugin_snapshot read_plugins(reshade::api::effect_runtime*);
bool owns_control_runtime(reshade::api::effect_runtime*);
std::string list_environments(reshade::api::effect_runtime*);
void select_plugins(reshade::api::effect_runtime*,const command&);
void reload_plugins(reshade::api::effect_runtime*,unsigned mask);
void set_plugin_display(reshade::api::effect_runtime*,std::optional<display_mode>,std::optional<unsigned>,std::optional<float>);
}
