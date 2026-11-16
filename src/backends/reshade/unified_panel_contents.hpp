// Included after the existing backend state/functions, inside its namespace.
void draw_unified_panel(effect_runtime* runtime,runtime_state& state)
{
    using namespace twinmeleon::ui;
    state.unified_ui.set_runtime_information(game_api_label(runtime->get_device()->get_api()),game_ngx_running());
    state.unified_assets.initialize(runtime->get_device(),addon_module);
    panel_widgets widgets(state.unified_ui,state.unified_assets,static_cast<HWND>(runtime->get_hwnd()));
    const auto dual=dual_nr_ui();
    const bool previous_enabled=state.unified_enabled;
    widgets.draw(state.independent_panel_visible,state.unified_enabled,[&](page current,auto& ui){
        state.unified_panel_draw.set_root(ImGui::GetIO().Ctx->CurrentWindow);
        if(!state.unified_panel_observed){state.unified_panel_observed=true;log(reshade::log::level::info,"Unified product panel drawn.");}
        if(!state.unified_ui.common_settings_error.empty()) {
            ui.help(state.unified_ui.common_settings_error+" — "+(state.unified_ui.chinese?"设置未能加载或保存，请检查设置文件或运行安装器修复。":"Settings could not be loaded or saved. Check the settings file or run the installer to repair it."),true);
        }
        if(current==page::compare) {
            using source = runtime_state::comparison_source;
            const auto label = [&](source value) {
                if (value == source::plugins) return state.unified_ui.chinese ? "插件双路" : "Two plugins";
                if (value == source::game_pipeline) return state.unified_ui.chinese ? "游戏管线前后 (实验性)" : "Before / after game pipeline (experimental)";
                return state.unified_ui.chinese ? "ReShade 效果前后" : "Before / after ReShade effects";
            };
            ui.field("source-field",ui.tr(text::source),ui.tr(twinmeleon::ui::tips::source), [&]{ui.combo("source",label(state.source),ui.tr(twinmeleon::ui::tips::source), [&]{
                for (const auto value : {source::plugins,source::reshade_effects,source::game_pipeline}) {
                    const auto unavailable=ui.disabled(value == source::plugins && !dual_nr_available(runtime),ui.tr(tips::pluginsUnavailable));
                    const auto hint=value==source::plugins?tips::sourcePlugins:value==source::game_pipeline?tips::sourcePipeline:tips::sourceReshade;
                    if (ui.choice(label(value),label(value),ui.tr(hint), state.source == value)) {
                        select_comparison_source(runtime,state,value);
                        ImGui::CloseCurrentPopup();
                    }
                }
            });});
            if(state.source==source::plugins) {
                if(ui.linked_help("plugin-guide",state.unified_ui.chinese?"在":"Configure the plugins to compare on the ",
                    ui.tr(text::plugins),state.unified_ui.chinese?"页签配置要比较的插件。":" tab.",ui.tr(tips::openPlugins))) {
                    state.unified_ui.selected=page::plugins;state.unified_ui.config(true);
                }
            } else {
                std::string guide=state.source==source::game_pipeline
                    ? (state.unified_ui.chinese?"在取源与校准中选择 TWAB，或录制目标效果的关闭／开启场景。":"Choose a TWAB or capture the target effect OFF / ON in Sources and calibration.")
                    : (state.unified_ui.chinese?"比较 ReShade 效果及相关插件处理前后的画面。":"Compare frames before and after ReShade effects and related add-ons.");
                if(state.source_switch_pending)guide+=state.unified_ui.chinese?" 正在关闭上一来源…":" Retiring the previous source…";
                else if(!state.unified_enabled)guide+=state.unified_ui.chinese?" 比较已关闭，显示原始游戏画面。":" Comparison is off. Showing the original game.";
                else if(!state.plugin_mode) {
                    if(!state.source_failure.empty())guide+=" "+state.source_failure;
                    else if(state.source_pair_ready)guide+=state.unified_ui.chinese?" 已取得当前来源的同帧配对。":" The current source has a same-frame pair.";
                    else guide+=state.unified_ui.chinese?" 正在等待当前来源的画面配对。":" Waiting for a frame pair from this source.";
                }
                ui.attached_help(guide,state.unified_enabled && !state.plugin_mode && !state.source_switch_pending &&
                    (!state.source_failure.empty() || !state.source_pair_ready));
            }
            if(state.source==source::game_pipeline && ui.button("acquire",ui.tr(text::acquire), ui.tr(twinmeleon::ui::tips::acquire)))ImGui::OpenPopup("Advanced source");
        }
        if(dual && (current==page::plugins || (state.plugin_mode && current==page::compare))) {
            bool enabled=state.unified_enabled && state.plugin_mode;
            dual(runtime,&state.unified_ui,&ui,true,&enabled,nullptr);
            if(current==page::plugins && enabled) {state.unified_enabled=true;if(!state.plugin_mode)select_comparison_source(runtime,state,runtime_state::comparison_source::plugins);}
        } else if(current==page::compare) {
            if(ImGui::BeginTable("source-lanes",2,ImGuiTableFlags_SizingStretchSame)) {
                for(unsigned side=0;side<2;++side) {
                    ImGui::TableNextColumn();
                    ui.status(ui.tr(side?text::bTitle:text::aTitle),state.source_pair_ready,lane_accent_color(side!=0),20);
                    ui.label_caption(side);
                }
                ImGui::EndTable();
            }
            const auto mode=state.display_compositor.mode();
            auto active=layout_for(mode);
            if(ui.checkbox("display-labels",state.unified_ui.chinese?"显示标签":"Show labels",ui.tr(twinmeleon::ui::tips::displayLabels), state.unified_ui.labels.display))state.unified_ui.config(true);
            if(ui.layouts(state.unified_ui.compare,active,[](auto value){return value!=layout::follow;})) {
                apply_player_layout(runtime,state,active);
            }
            float position=state.wipe_motion.position();
            if(ui.wipe_control("wipe",position))apply_wipe_position(runtime,state,position);
            ui.wipe_help();
            const auto surface=runtime->get_device()->get_resource_desc(runtime->get_current_back_buffer());
            const float aspect=surface.texture.height?static_cast<float>(surface.texture.width)/surface.texture.height:0.0F;
            if(ui.crop_control("crop-center",state.display_compositor.mode(),aspect))state.display_compositor.set_crop_position(state.unified_ui.crop_position);
            ui.crop_help();
        } else if(current==page::plugins) {
            ui.help(state.unified_ui.chinese?"此运行环境尚未安装双宿主组件。":"The dual-host component is not installed in this environment.",true);
        } else if(current==page::output) {
            bool audience=state.audience_output_enabled;
            if(ui.checkbox("audience",ui.tr(text::audEnable),ui.tr(twinmeleon::ui::tips::audience), audience))apply_output_request(state,audience);
            ui.attached_help(ui.tr(text::outputHelp));
            {
                const bool dx12=runtime->get_device()->get_api()==reshade::api::device_api::d3d12;
                const auto hint=ui.tr(tips::gamePostEffectsHint(state.plugin_mode,dx12,state.audience_game_post_effects,
                    twinmeleon::game_post_effects_session::policy.active(),state.audience_output_enabled));
                const auto unavailable=ui.disabled(!state.plugin_mode || !dx12,hint);
                if(ui.checkbox("audience-post-effects",ui.tr(text::replayGamePostEffects),hint, state.audience_game_post_effects)) {
                    apply_post_effects_request(state,state.audience_game_post_effects);
                }
            }
            ui.attached_help(ui.tr(text::replayGamePostEffectsHelp),true);
            ui.attached_help(ui.tr(text::replayGamePostEffectsRestart));
            if(twinmeleon::game_post_effects_session::restart_required(state.audience_game_post_effects))
                ui.attached_help(ui.tr(text::replayGamePostEffectsPending),true);
            if(state.plugin_mode && twinmeleon::downstream_replay::publishing())ui.replay_operation_queue();
            if(ui.checkbox("include",ui.tr(text::include),ui.tr(twinmeleon::ui::tips::includePanels), state.audience_include_reshade_ui))save_settings(state);
            if(ui.checkbox("audience-labels",state.unified_ui.chinese?"显示标签":"Show labels",ui.tr(twinmeleon::ui::tips::audienceLabels), state.unified_ui.labels.audience))state.unified_ui.config(true);
            const auto previous=state.capture_compositor.layout();
            auto active=layout_for(previous);
            if(ui.layouts(state.unified_ui.output,active,[](auto){return true;})) {
                apply_audience_layout(state,active);
            }
            ui.attached_help(ui.tr(text::mirrorHelp));
            if(state.capture_compositor.layout()!=twinmeleon::capture_layout::follow_player) {
                if(state.plugin_mode)ui.attached_help(twinmeleon::downstream_replay::publishing()?
                    (state.unified_ui.chinese?"独立布局使用已处理的各路画面；展开“重放操作队列”查看缺项。":"Independent layouts use the processed lane images. Expand Replay operation queue for missing operations."):
                    (state.unified_ui.chinese?"独立布局使用各路原始输出。游戏后效重放未启用。":"Independent layouts use the raw lane outputs. Game post-effects replay is off."));
            }
        } else if(current==page::settings) {
            ui.field("language-field",ui.tr(text::language),ui.tr(twinmeleon::ui::tips::language), [&]{ui.combo("language",state.unified_ui.chinese?"简体中文":"English",ui.tr(twinmeleon::ui::tips::language), [&]{
                if(ui.choice("en","English",ui.tr(twinmeleon::ui::tips::language), !state.unified_ui.chinese)){state.unified_ui.chinese=false;state.unified_ui.config(true);ImGui::CloseCurrentPopup();}
                if(ui.choice("zh","简体中文",ui.tr(twinmeleon::ui::tips::language), state.unified_ui.chinese)){state.unified_ui.chinese=true;state.unified_ui.config(true);ImGui::CloseCurrentPopup();}
            });});
            ui.section(ui.tr(text::controls));
            if(ui.checkbox("hotkeys",ui.tr(text::hotkeys),ui.tr(twinmeleon::ui::tips::hotkeys), state.unified_ui.hotkeys))state.unified_ui.config(true);
            if(ui.checkbox("passthrough",ui.tr(text::pass),ui.tr(twinmeleon::ui::tips::passthrough), state.unified_ui.passthrough))save_input_passthrough(state);
            ui.field("panel-key-field",ui.tr(text::panelKey),ui.tr(twinmeleon::ui::tips::panelKey), [&]{ui.key("panel-key",state.unified_ui.panel_key, ui.tr(twinmeleon::ui::tips::assignKey));});
            ui.field("reshade-panel-key-field",ui.tr(text::reshadePanelKey),ui.tr(twinmeleon::ui::tips::reshadeKey), [&]{ui.key("reshade-panel-key",state.unified_ui.reshade_panel_key, ui.tr(twinmeleon::ui::tips::assignKey));});
            ui.field("passthrough-key-field",ui.tr({"Input passthrough","输入透传"}),ui.tr(twinmeleon::ui::tips::passthroughKey), [&]{ui.key("passthrough-key",state.unified_ui.passthrough_key, ui.tr(twinmeleon::ui::tips::assignKey));});
            ui.field("label-key-field",ui.tr({"Labels","标签"}),ui.tr(twinmeleon::ui::tips::labelKey), [&]{ui.key("label-key",state.unified_ui.label_key, ui.tr(twinmeleon::ui::tips::assignKey));});
            ui.field("output-label-key-field",ui.tr({"Output labels","输出标签"}),ui.tr(twinmeleon::ui::tips::outputLabelKey), [&]{ui.key("output-label-key",state.unified_ui.output_label_key, ui.tr(twinmeleon::ui::tips::assignKey));});
            const auto screenshot_help=state.unified_ui.chinese?"点击设置快捷键。保存玩家端当前可见内容为 _screen.png，位于工作空间的 screenshots 文件夹；保存期间忽略新的截图请求。":"Click to assign a shortcut. Saves the current player view as _screen.png in the workspace screenshots folder. New screenshot requests are ignored until saving finishes.";
            const auto output_screenshot_help=state.unified_ui.chinese?"点击设置快捷键。保存观众全图 _output.png 和 A、B 两路完整画面 _output_A.png、_output_B.png，位于工作空间的 screenshots 文件夹。插件路尚未输出、等待输入或出错时，全图保留原图回退，独立截图全黑；原生侧按当前取源保存。需开启观众输出；保存期间忽略新的截图请求。":"Click to assign a shortcut. Saves the audience view as _output.png and the full A/B views as _output_A.png and _output_B.png in the workspace screenshots folder. A plugin lane with no output, including while starting, waiting for input or in error, uses the original-image fallback in the audience view and black in its separate screenshot. Native sides keep their current image source. Audience output must be enabled. New screenshot requests are ignored until saving finishes.";
            ui.field("screenshot-key-field",ui.tr({"Save display screenshot","保存屏幕截图"}),screenshot_help, [&]{ui.key("screenshot-key",state.unified_ui.screenshot_key,screenshot_help);});
            ui.field("output-screenshot-key-field",ui.tr({"Save output screenshot","保存输出截图"}),output_screenshot_help, [&]{ui.key("output-screenshot-key",state.unified_ui.output_screenshot_key,output_screenshot_help);});
            ui.field("move-key-field",ui.tr(text::moveKey),ui.tr(twinmeleon::ui::tips::moveKeys), [&]{const float width=(ImGui::GetContentRegionAvail().x-8)/2;ui.key("wipe-left",state.unified_ui.wipe_left,ui.tr(twinmeleon::ui::tips::assignKey), width);ImGui::SameLine();ui.key("wipe-right",state.unified_ui.wipe_right,ui.tr(twinmeleon::ui::tips::assignKey), width);});
            ui.field("crop-key-field",ui.tr(text::cropMoveKey),ui.tr(twinmeleon::ui::tips::cropKeys), [&]{const float width=(ImGui::GetContentRegionAvail().x-8)/2;ui.key("crop-left",state.unified_ui.crop_left,ui.tr(twinmeleon::ui::tips::assignKey), width);ImGui::SameLine();ui.key("crop-right",state.unified_ui.crop_right,ui.tr(twinmeleon::ui::tips::assignKey), width);});
            ui.section(ui.tr({"Divider and layout","分割线与布局"}));
            ui.divider_control();
            float acceleration=state.wipe_motion.acceleration_seconds();
            if(ui.value_slider("acceleration",ui.tr(text::accel),ui.tr(twinmeleon::ui::tips::acceleration), acceleration,0,2,panel_state{}.acceleration,"%.2f s")){state.wipe_motion.set_acceleration_seconds(acceleration);state.unified_ui.acceleration=acceleration;state.unified_ui.config(true);save_settings(state);}
            float speed=state.wipe_motion.maximum_speed_percent_per_second();
            if(ui.value_slider("speed",ui.tr(text::speed),ui.tr(twinmeleon::ui::tips::speed), speed,10,400,panel_state{}.speed,"%.0f %% / s")){state.wipe_motion.set_maximum_speed_percent_per_second(speed);state.unified_ui.speed=speed;state.unified_ui.config(true);save_settings(state);}
            if(ui.value_slider("layout-animation",ui.tr({"Layout animation","布局动画"}),ui.tr(twinmeleon::ui::tips::animation), state.unified_ui.layout_animation_seconds,0,10,panel_state{}.layout_animation_seconds,"%.2f s"))state.unified_ui.config(true);
            draw_label_settings(state.unified_ui,ui);
            ui.section(ui.tr(text::badge));
            if(ui.value_slider("badge-opacity",ui.tr(text::opacity),ui.tr(twinmeleon::ui::tips::badgeOpacity), state.unified_ui.badge_opacity,0,1,panel_state{}.badge_opacity,"%.2f"))state.unified_ui.config(true);
            const panel_state defaults;
            if(ui.color_pair_field("colors-field",ui.tr(text::badgeColors),ui.tr(twinmeleon::ui::tips::badgeColors), state.unified_ui.badge_a,state.unified_ui.badge_b,defaults.badge_a,defaults.badge_b))state.unified_ui.config(true);
            if(ui.button("save-all-defaults",state.unified_ui.chinese?"全部保存为默认":"Save all as default", ui.tr(twinmeleon::ui::tips::saveDefaults)))
                state.unified_ui.defaults_request=twinmeleon::installation::preference_defaults::settings;
        }
        state.default_settings.draw(state.unified_ui,ui);
        ImGui::SetNextWindowSizeConstraints(ImVec2(620,0),ImVec2(620,ImGui::GetIO().DisplaySize.y*0.9F));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding,panel_widgets::window_radius);
        ImGui::PushStyleColor(ImGuiCol_PopupBg,panel_background());
        if(ImGui::BeginPopupModal("Advanced source",nullptr,ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoScrollbar)) {
            ui.title_actions("source-title",ui.tr(text::acquire),1,[&]{if(ui.icon_button("close-source",panel_widgets::icon::close,ui.tr(twinmeleon::ui::tips::closeSource)))ImGui::CloseCurrentPopup();});
            const float height=std::max(1.0F,ImGui::GetIO().DisplaySize.y*0.9F-ImGui::GetCursorPosY()-ImGui::GetStyle().WindowPadding.y-ImGui::GetStyle().ItemSpacing.y);
            ui.scrollable("source-content",height,ui.tr(twinmeleon::ui::tips::scroll), state.source_panel_scroll,[&]{draw_settings_contents(runtime,&state,ui);});
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor();ImGui::PopStyleVar();
    },[&]{observe_dual_panel_input(runtime,state.unified_ui.panel_input,state.independent_panel_visible,state.unified_ui.binding!=nullptr);});
    const auto pass_key=state.input_passthrough_key,pass_mask=modifier_mask(state.input_passthrough_modifiers);
    sync_unified_input_settings(state);
    if(pass_key!=state.input_passthrough_key || pass_mask!=modifier_mask(state.input_passthrough_modifiers))save_settings(state);
    if(previous_enabled!=state.unified_enabled)apply_master_request(runtime,state,state.unified_enabled);
    else sync_comparison_source(runtime,state);
}
