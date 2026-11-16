// Included after runtime_state/backend functions, inside the add-on namespace.
void sync_comparison_label_names(effect_runtime* runtime,runtime_state& state)
{
    const bool zh=state.unified_ui.chinese;
    std::array<std::string,2> identities{"before","after"},defaults;
    if(state.plugin_mode) {
        const auto plugins=twinmeleon::ui::read_dual_nr_comparison_labels(runtime);
        identities=plugins.identities;
        defaults={state.unified_ui.tr(twinmeleon::ui::text::aTitle),state.unified_ui.tr(twinmeleon::ui::text::bTitle)};
    } else if(state.source==runtime_state::comparison_source::reshade_effects)
        defaults=zh?std::array<std::string,2>{"ReShade 效果前","ReShade 效果后"}:std::array<std::string,2>{"Before ReShade effects","After ReShade effects"};
    else defaults=zh?std::array<std::string,2>{"渲染管线前","渲染管线后"}:std::array<std::string,2>{"Before render pipeline","After render pipeline"};
    if(state.unified_ui.labels.reset_source(static_cast<unsigned>(state.source),identities,defaults))state.unified_ui.config(true);
}

bool render_comparison_labels(effect_runtime* runtime,runtime_state& state,ID3D11DeviceContext* context,
    ID3D11RenderTargetView* target,unsigned width,unsigned height,bool audience,
    const twinmeleon::ui::dual_nr_overlay_frame* completed_frame=nullptr,const char** failure=nullptr)
{
    if(!state.unified_enabled || state.source_switch_pending || !context || !target)return true;
    auto captions=state.unified_ui.labels.captions;
    auto mode=state.completed_label_mode;float wipe=state.completed_label_wipe;
    auto animation=state.completed_label_animation;
    twinmeleon::ui::comparison_label_notice notice;
    notice.show_regular=audience?state.unified_ui.labels.audience:state.unified_ui.labels.display;
    if(state.plugin_mode) {
        const auto completed=completed_frame?*completed_frame:twinmeleon::ui::read_dual_nr_overlay_frame(runtime);
        if(!completed.has_frame)return true;
        mode=completed.mode;wipe=completed.wipe;
        animation=completed.animation;
        const bool independent=audience && state.capture_compositor.layout()!=twinmeleon::capture_layout::follow_player;
        const auto content=twinmeleon::ui::comparison_output_labels(captions,state.unified_ui.chinese?"原生":"Native",completed.pair,completed.outputs,independent);
        captions=content.captions;notice.states=content.states;notice.chinese=state.unified_ui.chinese;
        if(notice.status_mask()) {
            const auto key=twinmeleon::ui::key_name(state.unified_ui,state.unified_ui.panel_key);
            notice.hint=state.unified_ui.chinese?"按"+key+"显示详情":"Press "+key+" for details";
        }
    } else if(!state.source_pair_ready)return true;
    if(audience && state.capture_compositor.layout()!=twinmeleon::capture_layout::follow_player) {
        mode=twinmeleon::ui::display_for(twinmeleon::ui::layout_for(state.capture_compositor.layout()));
        wipe=state.capture_compositor.wipe_position();
        animation=state.pair_renderer.completed_layout(2);
    }
    if((notice.show_regular || notice.status_mask()) &&
        !state.label_renderer.render(state.device.Get(),context,target,width,height,state.overlay_renderer,
            state.unified_ui.labels,captions,mode,wipe,audience,&animation,&notice)) {
        if(failure)*failure="label mesh";
        return false;
    }
    // The final divider must cover the labels, while management UI still draws
    // above both. Use the same completed split as the scene and captions.
    const float split=animation.valid?animation.divider:mode==twinmeleon::display_mode::wipe?wipe:-1;
    if(state.unified_ui.divider_width && split>0 && split<1) {
        twinmeleon::pair_render_settings divider{twinmeleon::pair_layout::divider_overlay,split,true};
        divider.divider_width_pixels=2.0F*state.unified_ui.divider_width;
        for(unsigned channel=0;channel<3;++channel)divider.divider_color[channel]=state.unified_ui.divider_color[channel];
        const bool rendered=state.pair_renderer.render(context,target,nullptr,nullptr,width,height,divider);
        if(!rendered && failure)*failure="divider overlay";
        return rendered;
    }
    return true;
}

// Both the ordinary path and the non-blocking FG path own states_mutex before
// entering this implementation. It never reacquires the non-recursive lock.
void render_display_labels_locked(effect_runtime* runtime,runtime_state& value,ID3D11DeviceContext* borrowed_context=nullptr,ID3D11Texture2D* borrowed_source=nullptr,
    const twinmeleon::ui::dual_nr_overlay_frame* completed_frame=nullptr)
{
    auto* state=&value;
    if(!state->unified_enabled)return;
    const auto completed=state->plugin_mode?(completed_frame?*completed_frame:twinmeleon::ui::read_dual_nr_overlay_frame(runtime)):twinmeleon::ui::dual_nr_overlay_frame{};
    if(state->plugin_mode?!completed.has_frame:!state->source_pair_ready)return;
    const char* failure="missing context or back buffer";
    HRESULT target_result=S_OK;
    D3D11_TEXTURE2D_DESC desc{};
    const auto draw=[&](ID3D11DeviceContext* context,ID3D11Texture2D* texture) {
        texture->GetDesc(&desc);
        D3D11_RENDER_TARGET_VIEW_DESC view{};view.Format=twinmeleon::compatible_view_format(desc.Format);view.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2D;
        ComPtr<ID3D11RenderTargetView> target;
        target_result=state->device->CreateRenderTargetView(texture,&view,&target);
        if(FAILED(target_result)){failure="CreateRenderTargetView";return false;}
        return render_comparison_labels(runtime,*state,context,target.Get(),desc.Width,desc.Height,false,state->plugin_mode?&completed:nullptr,&failure);
    };
    // DX12 consumes the overlay callback's existing acquired On12 surface;
    // DX11 uses its native immediate context. Drawing/state restoration is shared.
    const auto queue=runtime->get_command_queue();
    auto* context=state->d3d12_runtime?borrowed_context:reinterpret_cast<ID3D11DeviceContext*>(queue->get_immediate_command_list()->get_native());
    auto* source=state->d3d12_runtime?borrowed_source:reinterpret_cast<ID3D11Texture2D*>(runtime->get_current_back_buffer().handle);
    const bool rendered=context && source && draw(context,source);
    report_pair_renderer_dispatch(*state);
    if(!rendered && !state->label_draw_failure_reported) {
        std::ostringstream detail;
        detail<<"Comparison label final-surface draw failed: operation="<<failure
            <<", target_hr=0x"<<std::hex<<static_cast<unsigned>(target_result)
            <<", pair_operation="<<state->pair_renderer.last_failure_operation()
            <<", pair_hr=0x"<<static_cast<unsigned>(state->pair_renderer.last_failure_result())
            <<", device_removed_hr=0x"<<static_cast<unsigned>(state->device->GetDeviceRemovedReason())
            <<std::dec<<", texture="<<desc.Width<<"x"<<desc.Height
            <<", format="<<desc.Format<<", bind="<<desc.BindFlags<<", samples="<<desc.SampleDesc.Count;
        log(reshade::log::level::error,detail.str());
    }
    if(rendered && state->label_draw_failure_reported)
        log(reshade::log::level::info,"Comparison label final-surface drawing recovered.");
    state->label_draw_failure_reported=!rendered;
}

void render_display_labels(effect_runtime* runtime,ID3D11DeviceContext* borrowed_context=nullptr,ID3D11Texture2D* borrowed_source=nullptr)
{
    std::scoped_lock lock(states_mutex);
    if(auto* state=find_state(runtime))render_display_labels_locked(runtime,*state,borrowed_context,borrowed_source);
}

bool render_deferred_dual_overlay(effect_runtime* runtime)
{
    // The FG presentation thread must not wait on lifecycle or backend state.
    // Panel input stays live alongside cached drawing. Source/host processing
    // and audience surfaces are not advanced here.
    std::unique_lock lock(states_mutex,std::try_to_lock);
    if(!lock.owns_lock())return false;
    auto* state=find_state(runtime);
    if(!state)return true;
    if(state->independent_panel_visible) {
        state->unified_panel_draw.replay(*ImGui::GetForegroundDrawList(),state->unified_ui.panel_input);
        twinmeleon::ui::observe_dual_panel_input(runtime,state->unified_ui.panel_input,true,state->unified_ui.binding!=nullptr);
        if(twinmeleon::keyboard_window_focused(static_cast<HWND>(runtime->get_hwnd())) &&
            (!state->unified_ui.passthrough || state->unified_ui.panel_input.mouse_owned))runtime->block_input_next_frame();
    }
    if(!state->plugin_mode || !state->unified_enabled)return true;
    // Latch once, without consulting changing FG state or acquiring lifecycle.
    const auto completed=twinmeleon::ui::read_completed_dual_nr_overlay_frame(runtime);
    if(!state->d3d12_runtime){render_display_labels_locked(runtime,*state,nullptr,nullptr,&completed);return true;}
    const auto queue=runtime->get_command_queue();
    return state->d3d12_bridge.with_back_buffer(queue,runtime->get_current_back_buffer(),
        [&](ID3D11DeviceContext* context,ID3D11Texture2D* surface) {
            render_display_labels_locked(runtime,*state,context,surface,&completed);return true;
        });
}
