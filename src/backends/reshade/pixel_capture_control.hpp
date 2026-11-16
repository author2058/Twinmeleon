// Included after runtime_state and the backend's existing logging helpers.
std::string start_debug_pixel_capture(runtime_state& state) {
        if(!state.d3d12_runtime || !state.plugin_mode || !state.audience_output_enabled ||
            !state.capture_output_enabled || !state.audience_game_post_effects ||
            state.capture_compositor.layout()==twinmeleon::capture_layout::follow_player)
            throw std::runtime_error("Enable an independent output layout with game effects first.");
        const auto mode=state.display_compositor.mode();
        if(mode!=twinmeleon::display_mode::full_a && mode!=twinmeleon::display_mode::full_b)
            throw std::runtime_error("Select Full A or Full B in Comparison before collecting images.");
        const auto directory=twinmeleon::downstream_replay::request_pixel_capture(
            (twinmeleon::installation::game_directory()/L"Twinmeleon.ini").native());
        log(reshade::log::level::info,"Pixel capture started: "+directory);
        return directory;
}
void request_debug_pixel_capture(runtime_state& state) {
    try {
        start_debug_pixel_capture(state);
    }catch(const std::runtime_error& error) {
        log(reshade::log::level::error,"Pixel capture rejected: "+std::string(error.what()));
    }
}
