// Local transport adapter. The application operations above are also used by
// the panel; a future MCP adapter can call them without this mailbox protocol.
std::unique_ptr<twinmeleon::control::windows_mailbox> runtime_control;
std::optional<twinmeleon::control::command> screenshot_control,pixel_control;
runtime_state* capture_control_owner=nullptr;
std::string capture_control_directory;
std::string latest_control_request;
inline std::string control_bool(bool value){return value?"true":"false";}
void publish_control_response(const twinmeleon::control::command& request,std::string result) {
    if(!runtime_control)return;
    if(result.size()>twinmeleon::control::message_capacity) {
        log(reshade::log::level::error,"External runtime control response exceeded capacity: "+result);
        result=twinmeleon::control::response(request,"error","{}","Response exceeds the local protocol capacity; the complete response is recorded in the game log");
    }
    try{runtime_control->send(result);}
    catch(const twinmeleon::control::command_error& error){
        log(reshade::log::level::error,"External runtime control stopped: "+std::string(error.what()));runtime_control.reset();
    }
}
std::string control_snapshot(effect_runtime* runtime,runtime_state& state) {
    using namespace twinmeleon;
    const auto plugins=control::read_plugins(runtime);
    const auto player=state.plugin_mode?ui::layout_for(plugins.mode):ui::layout_for(state.display_compositor.mode());
    return "{\"pid\":"+std::to_string(GetCurrentProcessId())+",\"master\":"+control_bool(state.unified_enabled)+
        ",\"pluginSource\":"+control_bool(state.plugin_mode)+",\"sourceError\":"+control::json_string(state.source_failure)+
        ",\"plugins\":"+plugins.json+",\"display\":{\"layout\":"+control::json_string(control::layout_name(player))+
        ",\"wipe\":"+std::to_string(state.plugin_mode?plugins.wipe:state.wipe_motion.position())+
        ",\"divider\":"+std::to_string(state.unified_ui.divider_width)+",\"labels\":"+control_bool(state.unified_ui.labels.display)+
        "},\"output\":{\"enabled\":"+control_bool(state.audience_output_enabled)+",\"senderInitialized\":"+control_bool(state.spout_enabled)+
        ",\"layout\":"+control::json_string(control::layout_name(ui::layout_for(state.capture_compositor.layout())))+
        ",\"labels\":"+control_bool(state.unified_ui.labels.audience)+"},\"postEffects\":{\"requested\":"+control_bool(state.audience_game_post_effects)+
        ",\"informationActive\":"+control_bool(game_post_effects_session::policy.active())+
        ",\"replayEnabled\":"+control_bool(downstream_replay::enabled())+",\"publishing\":"+control_bool(downstream_replay::publishing())+
        ",\"restartRequired\":"+control_bool(game_post_effects_session::restart_required(state.audience_game_post_effects))+"}}";
}
void send_control_capture(const twinmeleon::control::command& request,std::string_view state,std::string_view result,std::string_view error={}) {
    if(request.id==latest_control_request)publish_control_response(request,twinmeleon::control::response(request,state,result,error));
    log(error.empty()?reshade::log::level::info:reshade::log::level::error,
        "External capture "+request.id+": "+std::string(state)+(error.empty()?"":"; "+std::string(error)));
    capture_control_owner=nullptr;capture_control_directory.clear();
}
void complete_control_screenshot(runtime_state& state,const twinmeleon::user_screenshot::result& result) {
    if(!screenshot_control || capture_control_owner!=&state)return;
    const auto request=std::move(*screenshot_control);screenshot_control.reset();
    std::string paths="[";bool first=true;
    for(const auto& path:result.paths)if(!path.empty()) {
        if(!first)paths+=",";first=false;
        paths+=twinmeleon::control::json_string(twinmeleon::installation::utf8(path.native()));
    }
    const auto snapshot="{\"capture\":{\"source\":"+twinmeleon::control::json_string(request.require("source"))+
        ",\"mode\":\"lossless\",\"paths\":"+paths+"]}}";
    send_control_capture(request,result.error.empty()?"completed":"error",snapshot,result.error);
}
void abort_control_capture(runtime_state& state,std::string_view error) {
    if(capture_control_owner!=&state)return;
    if(screenshot_control){send_control_capture(*screenshot_control,"error","{}",error);screenshot_control.reset();}
    if(pixel_control){send_control_capture(*pixel_control,"error","{}",error);pixel_control.reset();}
}
void apply_control_layout(effect_runtime* runtime,runtime_state& state,const twinmeleon::control::command& request) {
    using namespace twinmeleon;const control::layout_patch patch(request);
    if(patch.pair && !state.plugin_mode)throw control::command_error("Plugin comparison pair requires the plugin source");
    // Validate the selected pair before applying any other option in this patch.
    if(patch.pair)control::set_plugin_display(runtime,{},patch.pair,{});
    if(patch.player)apply_player_layout(runtime,state,*patch.player);
    if(patch.audience)apply_audience_layout(state,*patch.audience);
    if(patch.wipe)apply_wipe_position(runtime,state,*patch.wipe);
    if(patch.divider)state.unified_ui.divider_width=*patch.divider;
    if(patch.labels)state.unified_ui.labels.display=*patch.labels;
    if(patch.output_labels)state.unified_ui.labels.audience=*patch.output_labels;
    if(patch.divider || patch.labels || patch.output_labels) {
        state.unified_ui.config(true);
        if(!state.unified_ui.common_settings_error.empty())throw control::command_error("Settings were applied but could not be saved: "+state.unified_ui.common_settings_error);
    }
}
std::optional<std::string> execute_control(effect_runtime* runtime,runtime_state& state,const twinmeleon::control::command& request) {
    using namespace twinmeleon;
    const auto& operation=request.operation;std::string completion="applied";
    if(operation!="status" && operation!="environments")log(reshade::log::level::info,"External runtime control "+request.id+": "+operation);
    if(operation=="status") {request.only({});completion="ok";}
    else if(operation=="environments") {request.only({});return control::response(request,"ok","{\"environments\":"+control::list_environments(runtime)+"}");}
    else if(operation=="plugins") {control::select_plugins(runtime,request);completion="accepted";}
    else if(operation=="reload") {
        request.only({"lane"});const auto& lane=request.require("lane");
        if(lane!="a" && lane!="b" && lane!="both")throw control::command_error("Reload lane must be a, b or both");
        control::reload_plugins(runtime,lane=="a"?1:lane=="b"?2:3);completion="accepted";
    } else if(operation=="master" || operation=="output" || operation=="post-effects") {
        request.only({"enabled"});const auto enabled=control::boolean(request.require("enabled"));
        if(operation=="master")apply_master_request(runtime,state,enabled);
        else if(operation=="output")apply_output_request(state,enabled);
        else {
            if(!state.plugin_mode || !state.d3d12_runtime)throw control::command_error("Game post-effects require the DX12 plugin source");
            apply_post_effects_request(state,enabled);
            if(game_post_effects_session::restart_required(enabled))completion="restart_required";
        }
    } else if(operation=="layout")apply_control_layout(runtime,state,request);
    else if(operation=="panel") {request.only({"enabled"});state.independent_panel_visible=control::boolean(request.require("enabled"));}
    else if(operation=="capture") {
        request.only({"source"});const auto& source=request.require("source");
        if(screenshot_control || pixel_control)throw control::command_error("An external capture is already in progress");
        if(source=="pixels") {capture_control_directory=start_debug_pixel_capture(state);pixel_control=request;}
        else if(source=="display" || source=="audience") {
            if(!request_user_screenshot(state,source=="display"?screenshot_source::display:screenshot_source::audience))throw control::command_error("A screenshot is already in progress");
            screenshot_control=request;
        } else throw control::command_error("Capture source must be display, audience or pixels");
        capture_control_owner=&state;return {};
    } else throw control::command_error("Unknown runtime control operation: "+operation);
    return control::response(request,completion,control_snapshot(runtime,state));
}
void poll_runtime_control(effect_runtime* runtime,runtime_state& state) {
    if(!runtime_control)return;
    using namespace twinmeleon::control;
    if(pixel_control && capture_control_owner==&state) {
        const auto receipt=twinmeleon::downstream_replay::read_pixel_capture_receipt();
        if(!receipt.active) {
            const auto request=std::move(*pixel_control);pixel_control.reset();
            const auto error=receipt.finished?receipt.error:receipt.error.empty()?"Pixel capture ended without a completion receipt":receipt.error;
            const auto result="{\"capture\":{\"source\":\"pixels\",\"mode\":\"lossless\",\"directory\":"+json_string(capture_control_directory)+
                ",\"completed\":"+std::to_string(receipt.completed)+",\"target\":"+std::to_string(receipt.target)+"}}";
            send_control_capture(request,error.empty()?"completed":"error",result,error);
        }
    }
    // An idle frame must not construct a map/request or serialize a snapshot.
    std::optional<command> request;
    try {
        const auto message=runtime_control->receive();if(!message)return;
        if(!owns_control_runtime(runtime)){runtime_control->defer();return;}
        request.emplace(parse(*message));latest_control_request=request->id;
        if(const auto result=execute_control(runtime,state,*request))publish_control_response(*request,*result);
    } catch(const std::runtime_error& error) {
        const command empty;const auto& current=request?*request:empty;
        publish_control_response(current,response(current,"error","{}",error.what()));
        log(reshade::log::level::error,"External runtime control "+current.id+": "+error.what());
    }
}
void initialize_runtime_control() {
    try {auto server=std::make_unique<twinmeleon::control::windows_mailbox>();server->open();runtime_control=std::move(server);}
    catch(const twinmeleon::control::command_error& error){log(reshade::log::level::error,"External runtime control unavailable: "+std::string(error.what()));}
}
