// Included after the backend operations. Adapters and UI share application,
// persistence and source synchronization rather than editing compositor state.
void apply_master_request(effect_runtime* runtime,runtime_state& state,bool enabled) {
    state.unified_enabled=enabled;
    log(reshade::log::level::info,std::string("Twinmeleon master requested: enabled=")+(enabled?"true":"false"));
    sync_comparison_source(runtime,state);
    if(!enabled)set_twinmeleon_enabled(runtime,state,false);
    save_settings(state);
}
void apply_output_request(runtime_state& state,bool enabled) {
    set_audience_output_enabled(state,enabled);save_settings(state);
}
void apply_post_effects_request(runtime_state& state,bool enabled) {
    state.audience_game_post_effects=enabled;apply_audience_post_effects(state,true);save_settings(state);
    log(reshade::log::level::info,enabled?
        (twinmeleon::game_post_effects_session::policy.active()?
            (state.audience_output_enabled?"Audience game post-processing replay enabled.":"Game post-processing information updates enabled; audience output is off."):
            "Audience game post-processing replay saved; enable on next game launch."):
        "Audience game post-processing replay and information updates disabled immediately.");
}
void apply_player_layout(effect_runtime* runtime,runtime_state& state,twinmeleon::ui::layout value) {
    if(state.plugin_mode)twinmeleon::control::set_plugin_display(runtime,twinmeleon::ui::display_for(value),{},{});
    state.display_compositor.set_mode(twinmeleon::ui::display_for(value));save_settings(state);
}
void apply_audience_layout(runtime_state& state,twinmeleon::ui::layout value) {
    state.capture_compositor.set_layout(twinmeleon::ui::capture_for(value));save_settings(state);
}
void apply_wipe_position(effect_runtime* runtime,runtime_state& state,float value) {
    if(state.plugin_mode)twinmeleon::control::set_plugin_display(runtime,{},{},value);
    state.wipe_motion.set_position(value);state.display_compositor.set_wipe_position(value);
    state.capture_compositor.set_wipe_position(value);save_settings(state);
}
