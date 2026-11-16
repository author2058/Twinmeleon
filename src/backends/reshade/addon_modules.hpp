#pragma once
#include <Windows.h>

namespace twinmeleon::reshade_addon {
// The entry point owns ReShade registration. Modules only register their
// callbacks; source completion precedes the core's final-surface consumers.
bool register_dual_nr(HMODULE module);
void unregister_dual_nr();
void register_core(HMODULE module);
void unregister_core();
}
