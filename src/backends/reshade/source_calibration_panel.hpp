#pragma once
// Included after runtime_state and capture workflow functions, inside the host namespace.
const char* source_text(const runtime_state& state,const char* en,const char* zh) {return state.unified_ui.chinese?zh:en;}

void poll_twab_dialog(runtime_state& state)
{
    if(!state.twab_dialog.ready())return;
    try {
        const auto path=state.twab_dialog.take();
        if(path.empty())return; // The user cancelled; keep the active preview.
        if(state.twab_dialog_saving) {
            const bool dx12=state.twab_save_api==capture_timing_mode::generic_d3d12;
            const auto preview=dx12?state.generic_capture.preview_index():state.generic_d3d11.preview_index();
            if(preview!=state.twab_save_preview) {
                state.twab_dialog_status=source_text(state,"The preview changed while choosing a file; nothing was saved.","选择文件期间预览已改变，本次未保存。");
                state.twab_dialog_warning=true;
                return;
            }
            std::wstring saved;
            const bool stored=dx12?state.generic_capture.save_generated(path.native(),saved):state.generic_d3d11.save_generated(path.native(),saved);
            state.twab_dialog_warning=!stored;
            if(stored) {
                state.generic_active_preset_path=saved;
                (dx12?state.generic_preset_path:state.generic_d3d11_preset_path)=saved;
                save_settings(state);
                state.twab_dialog_status=std::string(source_text(state,"Saved: ","已保存："))+wide_path_to_utf8(saved);
            } else state.twab_dialog_status=dx12?state.generic_capture.workflow_status():state.generic_d3d11.workflow_status();
            log(stored?reshade::log::level::info:reshade::log::level::warning,state.twab_dialog_status);
        } else {
            const bool loaded=import_generic_preset(state,path.native(),state.twab_dialog_status);
            state.twab_dialog_warning=!loaded;
            if(loaded)save_settings(state);
            log(loaded?reshade::log::level::info:reshade::log::level::warning,state.twab_dialog_status);
        }
    } catch(const twinmeleon::ui::shell_dialog_error& error) {
        state.twab_dialog_status=error.what();state.twab_dialog_warning=true;log(reshade::log::level::error,state.twab_dialog_status);
    }
}

void start_twab_dialog(runtime_state& state,bool save)
{
    std::array<wchar_t,32768> module{};
    const auto length=GetModuleFileNameW(addon_module,module.data(),static_cast<DWORD>(module.size()));
    if(!length || length>=module.size())throw std::runtime_error("TWAB dialog add-on directory unavailable");
    auto initial=std::filesystem::path(module.data()).parent_path();
    const auto selected=std::filesystem::path(state.generic_active_preset_path).parent_path();
    if(!selected.empty() && std::filesystem::is_directory(selected))initial=selected;
    else if(std::filesystem::is_directory(initial/L"Presets"))initial/=L"Presets";
    state.twab_dialog_status.clear();state.twab_dialog_warning=false;state.twab_dialog_saving=save;
    state.twab_save_api=state.active_timing;
    state.twab_save_preview=state.active_timing==capture_timing_mode::generic_d3d12?state.generic_capture.preview_index():state.generic_d3d11.preview_index();
    try {state.twab_dialog.start(initial,save?twinmeleon::ui::file_dialog_kind::save_twab:twinmeleon::ui::file_dialog_kind::open_twab,state.unified_ui.chinese);}
    catch(const std::system_error& error) {state.twab_dialog_status=error.what();state.twab_dialog_warning=true;log(reshade::log::level::error,state.twab_dialog_status);}
}

void draw_generated_presets(runtime_state& state,twinmeleon::ui::panel_widgets& ui,bool busy)
{
    using namespace twinmeleon::ui;
    {const auto unavailable=ui.disabled(busy,ui.tr(tips::captureBusy));
    if(ui.button("generate",ui.tr(text::generate), ui.tr(twinmeleon::ui::tips::generate))) {
        state.generic_generation_status.clear();
        state.generic_generation_d3d11=state.generic_d3d11.started() && state.generic_d3d11.begin_generation();
        state.generic_generation_d3d12=state.generic_started && state.generic_capture.begin_generation();
        state.generic_generation_pending=state.generic_generation_d3d11 || state.generic_generation_d3d12;
    }
    }
    if(!state.generic_generation_status.empty())ui.attached_help(state.generic_generation_status,true);
    for(const auto api:{capture_timing_mode::generic_d3d12,capture_timing_mode::generic_d3d11}) {
        const bool dx12=api==capture_timing_mode::generic_d3d12;
        const auto& capture=dx12?state.generic_capture.generated():state.generic_d3d11.generated();
        const auto& status=dx12?state.generic_capture.workflow_status():state.generic_d3d11.workflow_status();
        if(!status.empty())ui.attached_help(std::string(dx12?"D3D12: ":"D3D11: ")+status,
            dx12?state.generic_capture.workflow_warning():state.generic_d3d11.workflow_warning());
        if(capture.qualified_count>capture.candidates.size())ui.attached_help(std::to_string(capture.qualified_count)+source_text(state," qualified; showing "," 项合格候选，显示前 ")+std::to_string(capture.candidates.size()));
        if(capture.site_limit_reached)ui.attached_help(source_text(state,"Binding-site candidates were ranked before the display limit.","绑定候选已先按证据排序，再截取显示范围。"));
        for(std::size_t index=0;index<capture.candidates.size();++index) {
            ImGui::PushID(static_cast<int>(index)+(dx12?20000:10000));
            const auto& candidate=capture.candidates[index];
            const bool active=state.active_timing==api && (dx12?state.generic_capture.preview_index():state.generic_d3d11.preview_index())==index;
            ui.label(std::string(dx12?"D3D12 ":"D3D11 ")+candidate.label,active?IM_COL32(115,206,239,255):IM_COL32(242,244,248,255));
            ui.attached_help(std::to_string(candidate.on_frames)+source_text(state," ON frames; OFF samples checked: "," 个 ON 帧；已检查 OFF 样本：")+std::to_string(candidate.off_samples_checked));
            if(active)ui.attached_help(source_text(state,"Current preview","当前预览"));
            else if(ui.button("preview",ui.tr(text::preview), ui.tr(twinmeleon::ui::tips::preview)))activate_generic_preview(state,api,index);
            ImGui::PopID();
        }
    }
    const bool ready=state.active_timing==capture_timing_mode::generic_d3d12?state.generic_capture.preview_ready():state.generic_d3d11.preview_ready();
    {const auto unavailable=ui.disabled(!ready || busy,ui.tr(busy?tips::captureBusy:tips::saveNeedsPair));
    if(ui.button("confirm-save",ui.tr(text::confirm), ui.tr(twinmeleon::ui::tips::saveTwab)))start_twab_dialog(state,true);
    }
    if(!ready)ui.attached_help(source_text(state,"Saving becomes available after this preview produces a live A/B pair.","当前预览产生实际 A/B 配对后，即可确认并保存。"),true);
}

void draw_source_diagnostics(runtime_state& state,twinmeleon::ui::panel_widgets& ui)
{
    const auto capture12=state.generic_capture.discovery_status();
    const auto match11=state.generic_d3d11.match_status();
    const auto match12=state.generic_capture.match_status();
    ui.diagnostic_text("D3D11 "+std::string(state.generic_d3d11.started()?"ready":"unavailable")+"; D3D12 "+(state.generic_started?"ready":"unavailable")+"; presents "+std::to_string(capture12.dxgi_present_calls));
    ui.diagnostic_text("D3D11 matched pairs: "+std::to_string(match11.complete_matches)+"; starts: "+std::to_string(match11.candidate_starts)+"; rejections: "+std::to_string(match11.candidate_rejections)+"; reselects: "+std::to_string(match11.provisional_replacements));
    ui.diagnostic_text("D3D12 matched pairs: "+std::to_string(match12.completed_pairs)+"; required condition failures: "+std::to_string(match12.required_condition_failures));
    if(!state.generic_capture.status().empty())ui.attached_help(state.generic_capture.status(),!state.generic_started || !state.source_pair_ready);
    const auto candidates=state.generic_capture.candidates();
    if(candidates.candidate_count)ui.foldout("templates",source_text(state,"Template diagnostics","模板诊断"),ui.tr(twinmeleon::ui::tips::templates), [&]{
        std::vector<std::uint32_t> live,unvalidated;
        for(std::uint32_t index=0;index<candidates.candidate_count;++index) {
            if(index==candidates.selected_candidate) {
                const auto& selected=candidates.candidates[index];
                ui.label(std::string(source_text(state,"Active: ","当前："))+selected.candidate_id.data());
                ui.attached_help("template "+std::to_string(selected.score)+"; observed "+std::to_string(selected.observed_score));
            } else (candidates.candidates[index].preview_available?live:unvalidated).push_back(index);
        }
        std::sort(live.begin(),live.end(),[&](auto left,auto right){
            const auto& a=candidates.candidates[left];const auto& b=candidates.candidates[right];
            if(a.observed_score!=b.observed_score)return a.observed_score>b.observed_score;
            if(a.score!=b.score)return a.score>b.score;return left<right;
        });
        const auto draw_candidate=[&](std::uint32_t index){
            const auto& candidate=candidates.candidates[index];ImGui::PushID(static_cast<int>(index));
            ui.label(candidate.candidate_id.data());ui.attached_help("template "+std::to_string(candidate.score)+"; observed "+std::to_string(candidate.observed_score));
            if(ui.button("preview-template",ui.tr(twinmeleon::ui::text::preview), ui.tr(twinmeleon::ui::tips::preview))) {
                const bool selected=state.generic_capture.select_candidate(index);
                log(selected?reshade::log::level::info:reshade::log::level::warning,std::string("Runtime template preview ")+(selected?"selected: ":"rejected: ")+candidate.candidate_id.data());
            }ImGui::PopID();
        };
        const auto count=std::min<std::size_t>(5,live.size());
        for(std::size_t i=0;i<count;++i)draw_candidate(live[i]);
        if(live.size()>count)ui.foldout("more-templates",source_text(state,"More live templates","更多可预览模板"),ui.tr(twinmeleon::ui::tips::templates), [&]{for(auto i=count;i<live.size();++i)draw_candidate(live[i]);});
        if(!unvalidated.empty())ui.foldout("unvalidated",source_text(state,"Unvalidated templates (diagnostic only)","未验证模板（仅诊断）"),ui.tr(twinmeleon::ui::tips::unvalidated), [&]{
            for(auto index:unvalidated){const auto& c=candidates.candidates[index];ui.help(std::string(c.candidate_id.data())+": "+std::to_string(c.score)+" / "+std::to_string(c.observed_score));}
        });
    });
}

void draw_settings_contents(effect_runtime* runtime,runtime_state* state,twinmeleon::ui::panel_widgets& ui)
{
    using namespace twinmeleon::ui;
    if(state->plugin_mode)ui.help(source_text(*state,"Manage two plugins on the Plugins page. These controls configure game-pipeline capture.","插件双路请在插件页管理；以下设置用于游戏管线取源。"));
    {const auto unavailable=ui.disabled(state->plugin_mode || state->twab_dialog.active(),ui.tr(state->plugin_mode?tips::sourceNeedsPipeline:tips::fileDialogOpen));
    if(state->twinmeleon_enabled && state->active_timing==capture_timing_mode::reshade_interval && state->capture_selector.refresh_requested())refresh_capture_backends(runtime,*state);
    const bool generic=state->active_timing!=capture_timing_mode::reshade_interval;
    if(generic) {
        poll_generic_generation(*state);
        ui.section(ui.tr(text::preset));
        if(ui.button("choose-twab",ui.tr(text::chooseTwab), ui.tr(twinmeleon::ui::tips::chooseTwab)))start_twab_dialog(*state,false);
        ui.single_line("selected-twab",state->generic_active_preset_path.empty()?ui.tr(text::noPreset):wide_path_to_utf8(state->generic_active_preset_path));
        ui.attached_help(std::string(source_text(*state,"Active command stream: ","当前命令流："))+(state->active_timing==capture_timing_mode::generic_d3d12?"D3D12":"D3D11"));
        ui.section(ui.tr(text::discover));ui.attached_help(ui.tr(text::discoverHelp));
        const auto capture11=state->generic_d3d11.capture_status();const auto capture12=state->generic_capture.discovery_status();
        const bool busy=twinmeleon::effect_capture_busy(capture11.state)||twinmeleon::effect_capture_busy(capture12.state)||state->generic_d3d11.generation_running()||state->generic_capture.generation_running();
        const float width=(ImGui::GetContentRegionAvail().x-ImGui::GetStyle().ItemSpacing.x)/2;
        {const auto capture_unavailable=ui.disabled(busy || (!state->generic_d3d11.started()&&!state->generic_started),ui.tr(busy?tips::captureBusy:tips::captureNotStarted));
        if(ui.button("capture-off",ui.tr(text::captureOff),ui.tr(twinmeleon::ui::tips::captureOff), ImVec2(width,panel_widgets::control_height)))log(request_generic_capture(*state,false)?reshade::log::level::info:reshade::log::level::error,"Effect OFF capture requested.");
        ImGui::SameLine();
        if(ui.button("capture-on",ui.tr(text::captureOn),ui.tr(twinmeleon::ui::tips::captureOn), ImVec2(width,panel_widgets::control_height)))log(request_generic_capture(*state,true)?reshade::log::level::info:reshade::log::level::error,"Effect ON capture requested.");
        }
        if(twinmeleon::effect_capture_busy(capture11.state))ui.attached_help("D3D11: "+std::to_string(capture11.sweep_frames_completed)+" / "+std::to_string(capture11.sweep_frames_total));
        if(capture12.sweep_active)ui.attached_help("D3D12: "+std::to_string(capture12.sweep_repetition+1)+" / "+std::to_string(capture12.sweep_repetition_count)+"; lists "+std::to_string(capture12.sweep_recorded_lists)+" / "+std::to_string(capture12.sweep_submitted_lists)+" / "+std::to_string(capture12.sweep_written_lists));
        if(capture11.state==twinmeleon::d3d11_probe_state::captured)ui.attached_help("D3D11 trace saved: "+std::to_string(capture11.sweep_id));
        if(capture12.state==twinmeleon::discovery_capture_state::captured)ui.attached_help(std::string(capture12.label==twinmeleon::discovery_capture_label::effect_on?"ON":"OFF")+" trace saved: "+std::to_string(capture12.sweep_written_lists)+" lists");
        if(capture11.state==twinmeleon::d3d11_probe_state::failed)ui.attached_help("D3D11 capture failed; events dropped "+std::to_string(capture11.observer_events_dropped)+"; overflow "+std::to_string(capture11.overflowed),true);
        if(capture12.state==twinmeleon::discovery_capture_state::failed)ui.attached_help("D3D12 capture failed; reason "+std::to_string(static_cast<unsigned>(capture12.failure)),true);
        draw_generated_presets(*state,ui,busy);
        const bool dx12=state->active_timing==capture_timing_mode::generic_d3d12;
        const auto occurrences=dx12?state->generic_capture.match_status().occurrences:state->generic_d3d11.match_status().occurrences;
        std::uint32_t selection=twinmeleon::runtime_occurrence_resolver::no_ordinal;
        if(twinmeleon::draw_runtime_occurrences(occurrences,selection,ui)) {
            const bool selected=dx12?state->generic_capture.select_occurrence(selection):state->generic_d3d11.select_occurrence(selection);
            log(selected?reshade::log::level::info:reshade::log::level::warning,"Runtime boundary selection "+std::string(selected?"applied: ":"rejected: ")+std::to_string(selection));
        }
        ui.section(source_text(*state,"Jitter compensation","抖动补偿"));
        if(ui.checkbox("jitter-enabled",ui.tr(text::jitter),ui.tr(twinmeleon::ui::tips::jitter), state->jitter_compensation_enabled)) {
            if(!state->jitter_compensation_enabled)twinmeleon::disable_jitter_session();
            const bool active=twinmeleon::jitter_session_enabled();
            for(auto& item:states) {
                item.second->jitter_compensation_enabled=state->jitter_compensation_enabled;
                item.second->generic_d3d11.set_jitter_enabled(active);
                item.second->generic_capture.set_jitter_enabled(active);
            }
            save_settings(*state);
        }
        const bool jitter_active=twinmeleon::jitter_session_enabled();
        ui.attached_help(source_text(*state,"Enabling requires a game restart. Disabling takes effect immediately.","开启需要重启游戏；关闭立即生效。"));
        if(twinmeleon::jitter_session_restart_required(state->jitter_compensation_enabled))
            ui.attached_help(source_text(*state,"Saved. Restart the game to enable jitter calibration.","已保存。重启游戏后启用抖动校准。"),true);
        {const auto jitter_unavailable=ui.disabled(!jitter_active,ui.tr(tips::jitterRequired));
        ui.field("jitter-mode",ui.tr(text::jitterMode),ui.tr(twinmeleon::ui::tips::jitterMode), [&]{ui.combo("mode",twinmeleon::temporal_jitter_compensation_name(state->jitter_compensation),ui.tr(twinmeleon::ui::tips::jitterMode), [&]{
            for(auto mode:twinmeleon::temporal_jitter_modes)if(ui.choice(twinmeleon::temporal_jitter_compensation_name(mode),twinmeleon::temporal_jitter_compensation_name(mode),ui.tr(twinmeleon::ui::tips::jitterMode), mode==state->jitter_compensation)) {
                state->jitter_compensation=mode;state->generic_d3d11.set_stabilization_mode(mode);state->generic_capture.set_stabilization_mode(mode);save_settings(*state);ImGui::CloseCurrentPopup();
            }
        });});
        {const auto calibrating=ui.disabled(dx12?state->generic_capture.jitter_calibrating():state->generic_d3d11.jitter_calibrating(),ui.tr(tips::jitterCalibrating));
        if(ui.button("jitter-recalibrate",source_text(*state,"Recalibrate","重新校准"), ui.tr(twinmeleon::ui::tips::recalibrate))) {
            if(dx12)state->generic_capture.calibrate_jitter();else state->generic_d3d11.calibrate_jitter();
        }
        }}
        if(jitter_active) {
            ui.attached_help(ui.tr(text::jitterHelp));
            ui.attached_help(dx12?state->generic_capture.jitter_status():state->generic_d3d11.jitter_status());
        }
        ui.foldout("source-diagnostics",ui.tr(text::diagnostics),ui.tr(twinmeleon::ui::tips::diagnostics), [&]{draw_source_diagnostics(*state,ui);});
    } else {
        ui.section(source_text(*state,"ReShade capture interval","ReShade 取源区间"));
        ui.help(active_capture_status(*state),!state->source_pair_ready);
        ui.attached_help(std::string("A: ")+twinmeleon::present_interval_backend::a_label());
        ui.attached_help("B: "+state->present_interval.b_label());
        ui.attached_help(source_text(*state,"ReShade UI is retained as an independent overlay above A/B.","ReShade 界面作为独立叠层保留在 A/B 比较结果上方。"));
    }
    }
    if(!state->twab_dialog_status.empty())ui.help(state->twab_dialog_status,state->twab_dialog_warning);
}
