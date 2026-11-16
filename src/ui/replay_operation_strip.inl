// Included in panel_widgets. Only the visible horizontal range is drawn.
const char* operation_queue_hint()const {
    return state_.chinese?"每秒更新；横条显示单帧，缺项列表汇总本周期。悬停查看编号和详情。":
        "Updated each second. The strip shows one frame; missing operations are collected over the period. Hover for details.";
}
const char* operation_queue_missing_hint()const {
    return state_.chinese?"本周期内检测到以下缺项；其私有处理已跳过，观众画面可能有差异。":
        "Missing operations were detected during this period. Their private processing was skipped; audience output may differ.";
}
float operation_queue_height(float width) {
    const auto ink=assets_.text_ink(14),button_ink=assets_.text_ink(16);
    const float line_step=ink.bottom+button_text_bottom_padding(control_height,button_ink.bitmap_height,button_ink.bottom)-ink.top;
    const auto text_height=[&](const std::string& value){return ink.bottom+static_cast<float>(assets_.wrap_lines(value,14,width).size()-1)*line_step;};
    // Header, strip, both explanations and two single-line missing entries.
    return ink.bottom+2*ImGui::GetStyle().CellPadding.y+40+text_height(operation_queue_hint())+
        text_height(operation_queue_missing_hint())+2*ink.bottom+5*ImGui::GetStyle().ItemSpacing.y;
}
void replay_operation_queue() {
    foldout("replay-operation-queue",state_.chinese?"重放操作队列":"Replay operation queue",tr(tips::replayQueue),state_.replay_operations_expanded,[&]{
        const auto pos=ImGui::GetCursorScreenPos();const float available=ImGui::GetContentRegionAvail().x;
        const float right=ImGui::GetWindowPos().x+ImGui::GetWindowSize().x-pos.x-available;
        const float width=std::max(1.0F,available-scrollbar_content_reserve(right));
        scrollable("operation-details",operation_queue_height(width),tr(tips::scroll),state_.replay_operations_scroll,[&]{
            const auto frame=twinmeleon::downstream_replay::operation_trace::read();
            operation_queue(frame);
            if(!frame.period.missing.empty()) {
                help(operation_queue_missing_hint(),true);
                for(const auto& operation:frame.period.missing)help("#"+std::to_string(operation.kind)+" "+operation.reason,true);
            }
        },true);
    });
}
void operation_queue(const twinmeleon::downstream_replay::operation_trace::frame& frame) {
    namespace trace=twinmeleon::downstream_replay::operation_trace;
    const auto skipped=std::count_if(frame.operations.begin(),frame.operations.end(),[](const auto& value){return value.failure!=0;});
    const auto title=(state_.chinese?"操作队列 · ":"Operation sequence · ")+std::to_string(frame.operations.size())+
        (state_.chinese?" · 已跳过 ":" · skipped ")+std::to_string(skipped);
    const auto statistics=frame.period.frames?
        (state_.chinese?"本周期：渲染 ":"Period: ")+std::to_string(frame.period.frames)+
            (state_.chinese?" 帧 · 缺项 ":" frames · incomplete ")+std::to_string(frame.period.missing_frames)+(state_.chinese?" 帧":""):
        (state_.chinese?std::string("本周期：统计中…"):std::string("Period: collecting…"));
    if(ImGui::BeginTable("operation-header",2,ImGuiTableFlags_SizingStretchProp|ImGuiTableFlags_NoSavedSettings)) {
        ImGui::TableSetupColumn("sequence",ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("statistics",ImGuiTableColumnFlags_WidthFixed,assets_.measure(statistics,14).x);
        ImGui::TableNextRow();ImGui::TableSetColumnIndex(0);label(title,skipped?warning_text_color():IM_COL32(170,181,196,255),14,true);
        ImGui::TableSetColumnIndex(1);label(statistics,frame.period.missing_frames?warning_text_color():IM_COL32(170,181,196,255),14,true);ImGui::EndTable();
    }
    if(frame.operations.empty()) {
        help(frame.period.frames?
            (state_.chinese?"本帧没有后效重放操作。":"This frame has no post-effects replay operations."):
            (state_.chinese?"正在等待本周期的操作快照。":"Waiting for this period's operation snapshot."));
        return;
    }
    constexpr float unit=4,height=20;
    const float width=ImGui::GetContentRegionAvail().x;
    ImGui::SetNextWindowContentSize(ImVec2(std::max(width,unit*static_cast<float>(frame.operations.size())),height));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(0,0));
    const bool visible=ImGui::BeginChild("g3-operation-strip",ImVec2(0,40),false,
        ImGuiWindowFlags_HorizontalScrollbar|ImGuiWindowFlags_NoBackground);
    if(visible) {
        const auto origin=ImGui::GetCursorScreenPos();
        const auto first=static_cast<std::size_t>(std::max(0.0F,ImGui::GetScrollX()/unit));
        const auto last=std::min(frame.operations.size(),first+static_cast<std::size_t>(std::ceil(width/unit))+2);
        auto* draw=ImGui::GetWindowDrawList();
        const auto mouse=ImGui::GetIO().MousePos;
        std::size_t hovered=frame.operations.size();
        if(ImGui::IsWindowHovered() && mouse.y>=origin.y && mouse.y<origin.y+height && mouse.x>=origin.x) {
            const float index=(mouse.x-origin.x)/unit;
            if(index<static_cast<float>(frame.operations.size()))hovered=static_cast<std::size_t>(index);
        }
        for(auto i=first;i<last;++i) {
            const auto& operation=frame.operations[i];
            const ImVec2 min(origin.x+unit*static_cast<float>(i),origin.y),max(min.x+unit,min.y+height);
            const auto color=operation.failure?(i==hovered?IM_COL32(248,120,128,255):IM_COL32(239,95,104,255)):
                (i==hovered?IM_COL32(105,230,155,255):IM_COL32(85,217,139,255));
            draw->AddRectFilled(min,max,tint(color));
            if(i==hovered) {
                const auto number=std::to_string(operation.kind);
                std::string detail="#"+number+" "+std::string(trace::name(operation.kind));
                detail+=(state_.chinese?" · 操作位置：":" · Sequence position: ")+std::to_string(i+1);
                if(operation.failure && operation.failure<=frame.failures.size())detail+=" · "+frame.failures[operation.failure-1];
                else detail+=state_.chinese?" · 支持本次处理（无私有依赖时仅执行原生操作）。":" · Supported for this use; native only when no private dependency exists.";
                tooltip(detail);
            }
        }
    }
    ImGui::EndChild();ImGui::PopStyleVar();
    help(operation_queue_hint());
}
