// Included after the backend state and logging helpers, inside its namespace.
bool request_user_screenshot(runtime_state& state,twinmeleon::screenshot_source source)
{
    if(!state.user_screenshot.request(source))return false;
    try {
        // Missing metadata is not evidence of HDR. Reject only a declared
        // linear/PQ/HLG surface which an ordinary SDR PNG cannot reproduce.
        if(state.screenshot_color_space!=reshade::api::color_space::unknown && state.screenshot_color_space!=reshade::api::color_space::srgb)
            throw std::runtime_error("PNG screenshot requires an SDR sRGB output; current color space="+std::to_string(static_cast<unsigned>(state.screenshot_color_space)));
        const auto workspace=twinmeleon::installation::installed_product::read(twinmeleon::installation::game_directory()).workspace;
        if(workspace.empty())throw std::runtime_error("Screenshot workspace is not configured");
        state.user_screenshot.destination(workspace/L"screenshots");
    } catch(const std::exception& error){state.user_screenshot.fail(error.what());}
    return true;
}
void complete_user_screenshots(effect_runtime* runtime)
{
    if(!twinmeleon::screenshot_in_flight.load(std::memory_order_acquire))return;
    std::scoped_lock lock(states_mutex);
    auto* state=find_state(runtime);if(!state)return;
    twinmeleon::d3d12_reshade_bridge::internal_command_scope internal(state->d3d12_runtime);
    state->user_screenshot.poll();
    if(state->user_screenshot.pending(twinmeleon::screenshot_source::display)) {
        const auto surface=runtime->get_current_back_buffer();
        if(state->d3d12_runtime) {
            // Only native surface access differs: the existing bridge supplies
            // the same D3D11 snapshot implementation and restores DX12 state.
            if(!state->d3d12_bridge.with_back_buffer(runtime->get_command_queue(),surface,
                [&](ID3D11DeviceContext* context,ID3D11Texture2D* texture){state->user_screenshot.capture(context,texture);return true;}))
                state->user_screenshot.fail("Screenshot final player surface could not be accessed");
        } else {
            ComPtr<ID3D11DeviceContext> context;state->device->GetImmediateContext(&context);
            state->user_screenshot.capture(context.Get(),reinterpret_cast<ID3D11Texture2D*>(surface.handle));
        }
    }
    if(state->user_screenshot.pending(twinmeleon::screenshot_source::audience) &&
        (!state->audience_output_enabled || !state->capture_output_enabled || !state->spout_enabled))
        state->user_screenshot.fail("Screenshot audience output is unavailable; enable audience output and wait for its first frame");
    if(const auto result=state->user_screenshot.collect()) {
        complete_control_screenshot(*state,*result);
        if(result->error.empty()) {
            for(const auto& path:result->paths)if(!path.empty())log(reshade::log::level::info,"Screenshot saved: "+twinmeleon::installation::utf8(path.native()));
        }
        else log(reshade::log::level::error,"Screenshot could not be saved: "+result->error);
    }
}
