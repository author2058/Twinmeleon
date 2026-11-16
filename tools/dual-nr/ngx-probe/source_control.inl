// Source module boundary: UI and external control retain the same selection,
// retry, ownership and GPU retirement operations.
namespace twinmeleon::control {
namespace {
void require_source(reshade::api::effect_runtime* runtime) {
    if(!normal_startup || !normal_configuration_attempted)throw command_error("Plugin session has not been configured");
    if(source_window && source_window!=static_cast<HWND>(runtime->get_hwnd()))throw command_error("Control runtime does not own the game window");
    if(close_requested)throw command_error("Game session is closing");
}
std::string selection_id(const ngx_environment::Session& selection,unsigned lane) {return selection.Id(lane);}
}
plugin_snapshot read_plugins(reshade::api::effect_runtime* runtime) {
    std::scoped_lock lock(ngx_source::lifecycle_mutex);require_source(runtime);
    const auto outputs=OutputStatusLocked();
    const auto& saved=saved_selection?*saved_selection:ngx_managed::selection;
    const auto& requested=pending_session?*pending_session:UserSelectionBaseline();
    plugin_snapshot result;
    result.changing=pending_session.has_value() || selection_retiring || outputs.preparing!=0;
    result.failed=processing_failed || !normal_error.empty() || outputs.failed!=0;
    result.json="{\"changing\":"+std::string(result.changing?"true":"false")+",\"failed\":"+(result.failed?"true":"false")+
        ",\"enabled\":"+(ui_enabled?"true":"false")+",\"error\":"+json_string(normal_error)+",\"lanes\":[";
    for(unsigned slot=0;slot<2;++slot) {
        if(slot)result.json+=',';
        const auto* source=ngx_source::session.get();const auto process=source?source->lanes[slot].process:nullptr;
        const bool running=process && WaitForSingleObject(process,0)==WAIT_TIMEOUT;
        const bool loaded=running && !ngx_source::startup.LaneBusy(slot);
        result.json+="{\"lane\":"+json_string(slot?"b":"a")+",\"active\":"+json_string(loaded?selection_id(ngx_managed::selection,slot):std::string{})+
            ",\"applied\":"+json_string(selection_id(ngx_managed::selection,slot))+
            ",\"saved\":"+json_string(selection_id(saved,slot))+",\"requested\":"+json_string(selection_id(requested,slot))+
            ",\"draft\":"+json_string(slot?environment_panel.b:environment_panel.a)+",\"hostPid\":"+std::to_string(source?source->shared->lanes[slot].host_pid:0)+
            ",\"hostRunning\":"+(running?"true":"false")+
            ",\"player\":"+json_string(ui::lane_output_key(outputs.state(slot)))+",\"audience\":"+json_string(ui::lane_output_key(outputs.state(slot,true)))+
            ",\"error\":"+json_string(OutputStatusDetail(slot,false)) +",\"audienceError\":"+json_string(OutputStatusDetail(slot,true))+"}";
    }
    {std::scoped_lock display_lock(ngx_source::display_mutex);
        result.mode=ngx_source::DisplayMode(ngx_source::display.mode);result.pair=ngx_source::display.pair;result.wipe=ngx_source::display.wipe;
        result.json+="],\"displayMode\":"+std::to_string(static_cast<unsigned>(ngx_source::DisplayMode(ngx_source::display.mode)))+
            ",\"pair\":"+std::to_string(ngx_source::display.pair)+",\"wipe\":"+std::to_string(ngx_source::display.wipe)+"}";}
    return result;
}
bool owns_control_runtime(reshade::api::effect_runtime* runtime) {
    std::scoped_lock lock(ngx_source::lifecycle_mutex);
    return !source_window || source_window==static_cast<HWND>(runtime->get_hwnd());
}
std::string list_environments(reshade::api::effect_runtime* runtime) {
    std::scoped_lock lock(ngx_source::lifecycle_mutex);require_source(runtime);
    const auto entries=ngx_environment::List(ngx_managed::selection.workspace);std::string result="[";bool first=true;
    for(const auto& entry:entries) {
        if(!first)result+=',';first=false;
        result+="{\"id\":"+json_string(entry.id)+",\"name\":"+json_string(entry.label)+",\"unavailable\":"+json_string(entry.UnavailableReason())+"}";
    }
    return result+"]";
}
void select_plugins(reshade::api::effect_runtime* runtime,const command& request) {
    request.only({"a","b"});
    if(!request.contains("a")&&!request.contains("b"))throw command_error("Specify at least one plugin lane");
    std::scoped_lock lock(ngx_source::lifecycle_mutex);require_source(runtime);
    const auto& baseline=UserSelectionBaseline();auto ids=std::array{baseline.Id(0),baseline.Id(1)};
    auto entries=baseline.startup_entry;
    for(unsigned slot=0;slot<2;++slot) {
        const auto key=slot?"b":"a";
        if(request.contains(key)) {
            const auto& value=request.require(key);const auto id=value=="none"?std::string{}:value;
            if(id!=ids[slot])entries[slot].clear();ids[slot]=id;
        }
    }
    auto selection=ngx_environment::Select(baseline.workspace,ids[0],ids[1],entries,baseline.synchronous_startup);
    ApplyUserSelection(std::move(selection));
    environment_panel.a=ids[0];environment_panel.b=ids[1];environment_panel.initialized=true;
}
void reload_plugins(reshade::api::effect_runtime* runtime,unsigned mask) {
    std::scoped_lock lock(ngx_source::lifecycle_mutex);require_source(runtime);
    auto selected=UserSelectionBaseline();unsigned active=0;
    for(const auto& lane:selected.lanes)active|=1u<<lane.slot;
    if(!(active&mask))throw command_error("No plugin is selected in the requested lane");
    if(!ui_enabled)throw command_error("Enable Twinmeleon before reloading a plugin");
    ApplyUserSelection(std::move(selected),mask&active);
}
void set_plugin_display(reshade::api::effect_runtime* runtime,std::optional<display_mode> mode,std::optional<unsigned> pair,std::optional<float> wipe) {
    std::scoped_lock lock(ngx_source::lifecycle_mutex);require_source(runtime);
    const auto& selected=pending_session?*pending_session:UserSelectionBaseline();
    if(pair && selected.lanes.size()==1 && *pair!=selected.lanes[0].slot+1)throw command_error("Comparison pair does not include the selected plugin lane");
    ngx_source::DisplaySettings settings;{std::scoped_lock display_lock(ngx_source::display_mutex);settings=ngx_source::display;}
    if(mode)settings.mode=ngx_source::PrivateMode(*mode);if(pair)settings.pair=*pair;if(wipe)settings.wipe=*wipe;
    CommitDisplaySettings(settings);
}
}
