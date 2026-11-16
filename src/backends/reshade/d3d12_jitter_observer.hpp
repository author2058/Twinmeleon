#pragma once
namespace twinmeleon
{
void register_d3d12_jitter_observer(bool startup_enabled);
void unregister_d3d12_jitter_observer();
bool jitter_session_enabled();
bool jitter_session_restart_required(bool requested);
void disable_jitter_session();
}
