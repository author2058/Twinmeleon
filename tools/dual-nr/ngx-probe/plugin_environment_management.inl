// Included after the source module's existing session lifecycle functions.
void PollPluginEnvironments() {
    if(!normal_startup || ngx_managed::selection.workspace.empty() || ngx_workspace::change.Busy())return;
    auto& catalog=plugin_catalog;
    // Bind starts the async scan once the workspace is known, even with the panel closed.
    catalog.Bind(saved_selection?*saved_selection:ngx_managed::selection,environment_panel);
    if(catalog.Poll(environment_panel,twinmeleon::keyboard_window_focused(source_window))) {
        const auto metadata=[&](ngx_environment::Session& session) {
            for(auto& lane:session.lanes)for(const auto& entry:environment_panel.entries)if(lane.id==entry.id) {
                lane.label=entry.label;break;
            }
        };
        metadata(ngx_managed::selection);if(saved_selection)metadata(*saved_selection);if(pending_session)metadata(*pending_session);
    }
    if(catalog.delete_pending.empty())return;
    if(!catalog.delete_retiring) {
        const auto id=catalog.delete_pending;
        auto saved=saved_selection?*saved_selection:ngx_managed::selection;
        const auto remove=[&](ngx_environment::Session& session) {
            std::erase_if(session.lanes,[&](const auto& lane){return lane.id==id;});
        };
        remove(saved);ngx_environment::Save(normal_session_path,saved);saved_selection=std::move(saved);
        auto active=ngx_managed::selection;catalog.delete_mask=0;
        for(const auto& lane:active.lanes)if(lane.id==id)catalog.delete_mask|=1u<<lane.slot;
        remove(active);
        if(catalog.delete_mask)RequestSession(std::move(active));
        if(environment_panel.a==id){environment_panel.a.clear();environment_panel.startup_entry[0].clear();}
        if(environment_panel.b==id){environment_panel.b.clear();environment_panel.startup_entry[1].clear();}
        catalog.delete_retiring=true;
    }
    if(pending_session)return;
    for(unsigned slot=0;slot<2;++slot)if((catalog.delete_mask&(1u<<slot)) && ngx_source::startup.LaneBusy(slot))return;
    if(catalog.delete_mask && !normal_error.empty()) {
        catalog.delete_pending.clear();catalog.delete_retiring=false;
        throw std::runtime_error("Environment deletion stopped during host retirement: "+normal_error);
    }
    for(unsigned slot=0;slot<2;++slot)if((catalog.delete_mask&(1u<<slot)) && ngx_source::session && ngx_source::session->lanes[slot].process) {
        catalog.delete_pending.clear();catalog.delete_retiring=false;
        throw std::runtime_error("Environment deletion stopped: its host process still owns the directory");
    }
    catalog.Erase();
}
std::optional<ngx_environment::Compatibility> RunningEnvironmentCompatibility(std::string_view id) {
    const auto* source=ngx_source::session.get();
    if(id.empty() || !source || !ui_enabled || close_requested)return std::nullopt;
    const auto& selection=ngx_managed::selection;
    for(const auto& lane:selection.lanes) {
        if(lane.id!=id)continue;
        const auto slot=lane.slot;
        if(ngx_source::startup.LaneBusy(slot))return std::nullopt;
        const auto process=source->lanes[slot].process;
        const auto& shared=source->shared->lanes[slot];
        if(!process || !shared.host_pid || shared.failed || WaitForSingleObject(process,0)!=WAIT_TIMEOUT)return std::nullopt;
        return ngx_environment::Compatibility{selection.replay[slot],lane.compatibility.native_object_query};
    }
    return std::nullopt;
}
