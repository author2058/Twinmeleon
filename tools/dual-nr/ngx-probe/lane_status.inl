// Included in the observer's anonymous namespace. All UI and transition logs
// consume this classification; no plugin identity or timeout participates.
std::string OutputStatusDetail(unsigned slot,bool audience) {
    if(audience && (audience_status_failed&(1u<<slot)))return audience_status_error;
    if(!LaneError(slot).empty())return LaneError(slot);
    if(!normal_error.empty())return normal_error;
    const auto* source=ngx_source::session.get();
    if(!source)return {};
    if(const auto failed=source->shared->failed;failed>0 && failed<=2)return source->shared->lanes[failed-1].error;
    const auto& selected=pending_session?*pending_session:ngx_managed::selection;
    const int lane=normal_startup?selected.Index(slot):static_cast<int>(slot);
    if(lane>=0 && !ngx_source::startup.LaneBusy(normal_startup?slot:static_cast<unsigned>(lane))) {
        const auto& shared=source->shared->lanes[normal_startup?slot:static_cast<unsigned>(lane)];
        if(shared.failed)return shared.error;
    }
    return {};
}
twinmeleon::ui::comparison_output_status OutputStatusLocked() {
    using namespace twinmeleon::ui;
    auto result=output_status;
    result.selected=result.preparing=result.failed=0;
    const auto& selection=pending_session?*pending_session:ngx_managed::selection;
    const auto* source=ngx_source::session.get();
    for(unsigned slot=0;slot<2;++slot) {
        const unsigned bit=1u<<slot;
        const int index=normal_startup?selection.Index(slot):slot<ngx_source::lane_count?static_cast<int>(slot):-1;
        const unsigned lane=normal_startup?slot:static_cast<unsigned>(index);
        lane_output_facts facts;
        facts.selected=index>=0;facts.enabled=ui_enabled&&!close_requested;
        facts.failed=facts.selected && (processing_failed || !normal_error.empty() || !LaneError(slot).empty() || (source && source->shared->failed));
        unsigned supplied=0,producing=0,required=0,submitted=0,completed=0;
        bool busy=false,input_pending=false;
        if(facts.selected) {
            const auto& input=ngx_source::input_contracts[lane];
            supplied=input.stages;
            busy=ngx_source::startup.LaneBusy(lane);
            facts.starting=(pending_session && (selection_changes&bit)) || busy ||
                (ngx_source::startup.Busy() && ngx_source::startup.bank_work_stage==3);
            facts.rebuilding=(ngx_source::startup.rebuild_mask&(1u<<lane)) ||
                (ngx_source::startup.Busy() && ngx_source::startup.bank_work_stage<3 && (supplied&(1u<<ngx_source::startup.bank_work_stage)));
            if(source && !busy) {
                const auto& transport=source->lanes[lane];
                const auto& shared=source->shared->lanes[lane];
                facts.failed|=shared.failed!=0;
                input_pending=transport.pending.has_value();
                facts.starting|=input_pending && transport.bootstrap;
                producing=source->image_input_stages[lane];
                submitted=shared.submitted;completed=shared.completed;
            }
            required=input.ImageInputStages(producing);
            facts.image_input_observed=input.ImageInputObserved(ngx_source::last_input_stages,producing);
            facts.image=(result.display&bit)!=0;
            result.selected|=bit;
        }
        result.player[slot]=classify_lane_output(facts);
        auto audience=facts;
        audience.image=(result.audience&bit)!=0;
        audience.failed|=ngx_source::audience_enabled && (audience_status_failed&bit) && !audience.image;
        result.spectator[slot]=classify_lane_output(audience);
        if(lane_output_preparing(result.player[slot]))result.preparing|=bit;
        if(result.player[slot]==lane_output_state::error)result.failed|=bit;
        static std::array<std::array<lane_output_state,2>,2> previous{};
        for(unsigned target=0;target<2;++target) {
            const auto value=result.state(slot,target!=0);
            if(value==previous[target][slot])continue;
            previous[target][slot]=value;
            const auto detail=value==lane_output_state::error?OutputStatusDetail(slot,target!=0):std::string{};
            WriteRecord("lane_output_state",",\"lane\":"+std::to_string(slot)+",\"target\":"+JsonString(target?"audience":"player")+
                ",\"state\":"+JsonString(lane_output_key(value))+",\"message\":"+JsonString(lane_output_text(value,false))+
                ",\"required_stages\":"+std::to_string(required)+",\"observed_stages\":"+std::to_string(ngx_source::last_input_stages)+
                ",\"supplied_stages\":"+std::to_string(supplied)+",\"producing_stages\":"+std::to_string(producing)+
                ",\"input_pending\":"+(input_pending?"true":"false")+
                ",\"submitted\":"+std::to_string(submitted)+",\"completed\":"+std::to_string(completed)+
                ",\"detail\":"+JsonString(detail),true);
        }
    }
    return result;
}
twinmeleon::ui::lane_indicator_state LaneIndicator(const twinmeleon::ui::comparison_output_status& status,unsigned slot,double seconds) {
    using namespace twinmeleon::ui;
    auto value=status.state(slot);
    if(value==lane_output_state::ready && ngx_source::audience_enabled)value=status.state(slot,true);
    return {value,ngx_source::StartupOpacity(seconds)};
}
