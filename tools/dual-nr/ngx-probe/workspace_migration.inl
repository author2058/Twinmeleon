// Included inside the source module after its session lifecycle functions.
void WorkspaceStatus(const std::string& message,const std::string& chinese={},bool warning=false) {
    ngx_workspace::change.status=message;
    ngx_workspace::change.status_zh=chinese.empty()?message:chinese;
    ngx_workspace::change.status_warning=warning;
    Write("workspace_change",",\"detail\":"+JsonString(message));
}
bool ReopenWorkspaceLog(const std::filesystem::path& directory) {
    ngx_managed::log_directory=directory/L"logs";
    return twinmeleon::logging::Configure(ngx_managed::log_directory,"game",0,[](const char* error){reshade::log::message(reshade::log::level::error,error);});
}
void PollWorkspaceChange() {
    auto& change=ngx_workspace::change;
    if(change.picker.ready()) {
        const auto target=change.picker.take();
        if(target.empty())return;
        if(std::filesystem::equivalent(target,ngx_managed::selection.workspace))return;
        try{ngx_environment::usage::CheckWorkspace(ngx_managed::selection.workspace,target,ngx_environment::usage::Users());}
        catch(const ngx_environment::usage::Conflict& conflict){WorkspaceStatus(conflict.Message(false),conflict.Message(true),true);return;}
        // Validate the paths before unloading; the full file inventory is built
        // after the hosts exit, so their final saved settings are included.
        twinmeleon::ui::workspace_files::make_plan(ngx_managed::selection.workspace,target,{});
        change.previous=ngx_managed::selection;change.saved=saved_selection?*saved_selection:change.previous;change.target=target;
        RequestSession(ngx_environment::Select(change.previous.workspace,"",""));
        change.retiring=true;WorkspaceStatus("Stopping plugins before moving workspace…","正在停止插件并释放工作目录…");
    }
    if(change.retiring && !pending_session && !ngx_source::startup.LaneBusy(0) && !ngx_source::startup.LaneBusy(1)) {
        if(!normal_error.empty() || (ngx_source::session && (ngx_source::session->lanes[0].process || ngx_source::session->lanes[1].process))) {
            change.retiring=false;WorkspaceStatus("Workspace move stopped: plugin hosts have not released their files. "+normal_error,"迁移已停止：插件宿主未完成文件释放。"+normal_error,true);return;
        }
        WorkspaceStatus("Moving runtime files…","正在迁移运行文件…");
        try {
            change.work=std::async(std::launch::async,[previous=change.previous,saved=change.saved,target=change.target]{
                twinmeleon::logging::Shutdown();
                return ngx_workspace::Transfer(previous,saved,target);
            });
        }catch(const std::system_error& error){change.retiring=false;RequestSession(change.previous);WorkspaceStatus(std::string("Workspace worker could not start: ")+error.what(),{},true);return;}
        change.retiring=false;
    }
    if(change.work.valid() && change.work.wait_for(std::chrono::milliseconds(0))==std::future_status::ready) {
        std::optional<ngx_workspace::Outcome> outcome;
        try {outcome=change.work.get();}
        catch(const std::runtime_error& error) {
            // Copy/validation errors leave the original runtime files and the
            // saved session intact. Resume that known original, report the error.
            const bool logging=ReopenWorkspaceLog(change.previous.workspace);RequestSession(change.previous);
            const std::string detail=std::string(error.what())+(logging?"":"; logging also failed to reopen, see ReShade.log");
            WorkspaceStatus("Workspace move failed; original retained: "+detail,"工作目录迁移失败，原目录保留："+detail,true);
            return;
        }
        const bool logging=ReopenWorkspaceLog(outcome->active.workspace);
        saved_selection=outcome->saved;
        // Apply from an empty selection in the new root, preserving the user's
        // original enabled state and each lane's replay/startup-entry choice.
        ngx_managed::selection=ngx_environment::Select(outcome->active.workspace,"","");ngx_managed::ConfigureInputs();
        environment_panel.Refresh(ngx_managed::selection);
        RequestSession(std::move(outcome->active));
        const std::string detail=outcome->files.cleanup_error+(logging?"":"; logging failed to reopen, see ReShade.log");
        WorkspaceStatus("Workspace moved. "+detail,"工作目录已迁移。"+detail,!detail.empty());
    }
}
