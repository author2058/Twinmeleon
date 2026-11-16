// Final-surface publication and per-lane availability. The caller supplies the
// current game surface whenever a comparison side has no current result.
bool twinmeleon::ui::consume_dual_nr_audience(reshade::api::effect_runtime* runtime,
    ID3D11Device* device,ID3D11DeviceContext* context,bool enabled,void* data,dual_nr_audience_draw draw) {
    std::scoped_lock lock(ngx_source::lifecycle_mutex);
    if(source_window && runtime->get_hwnd()!=source_window)return false;
    ngx_source::audience_enabled=enabled;
    auto* source=ngx_source::session.get();
    // Native FG's extra physical presents do not end another game frame or
    // consume a receipt already being prepared for the next real frame.
    if(source && !source->frame_outputs.begin_audience_frame(
        twmn_source_presentation::OwnsScene(static_cast<HWND>(runtime->get_hwnd()))))return false;
    ngx_source::last_input_stages=std::exchange(ngx_source::observed_input_stages,0u);
    const unsigned received=source?source->frame_outputs.complete():0u;
    const unsigned late=source?std::exchange(source->audience_late_processed,0u):0u;
    unsigned error_slots=3u&~late;
    downstream_replay::final_frame final;
    downstream_replay::output_health health;
    audience_status_failed=0;
    audience_status_error.clear();
    const bool post_effects=downstream_replay::publishing() && ngx_source::source_api==12;
    if(post_effects) {
        static unsigned long long seen=0;
        if(downstream_replay::latest(final,&health)) {
            const bool fresh=final.serial!=seen;seen=final.serial;
            if(!fresh)final={}; // An earlier scene is never a current-frame result.
        }
    }
    if(!audience_pending_error.empty()) {
        health.failed=true;health.error=std::move(audience_pending_error);audience_pending_error.clear();
    }
    struct FrameEnd {
        ngx_source::AudiencePair* pair;
        ~FrameEnd(){if(pair)pair->EndFrame();}
    } frame_end{source?&source->audience:nullptr};
    unsigned requested=0;
    const auto& selected=pending_session?*pending_session:ngx_managed::selection;
    for(unsigned slot=0;slot<2;++slot)
        if(normal_startup?selected.Index(slot)>=0:slot<ngx_source::lane_count)requested|=1u<<slot;
    // Player completion is independent of audience transport/replay failures.
    output_status.display=(source?source->frame_outputs.complete_display(received,twmn_source_fg::Active()):0u)&requested;
    auto status=[&](unsigned available) {
        static unsigned previous_requested=UINT_MAX,previous_available=UINT_MAX,previous_player=UINT_MAX;
        output_status.audience=available&requested;
        if(enabled) {
            audience_status_failed=health.failed?(error_slots&requested&~available):0;
            if(health.failed)audience_status_error=health.error;
        }
        const auto current_status=OutputStatusLocked();
        if(previous_requested!=requested || previous_available!=output_status.audience || previous_player!=output_status.display) {
            const auto fg=twmn_source_fg::Read(runtime->get_current_back_buffer().handle);
            WriteRecord("lane_output_availability",",\"requested_slots\":"+std::to_string(requested)+
                ",\"runtime\":"+std::to_string(reinterpret_cast<uintptr_t>(runtime))+
                ",\"back_buffer\":"+std::to_string(runtime->get_current_back_buffer().handle)+
                ",\"fg_known\":"+std::string(fg.known?"true":"false")+
                ",\"fg_generated\":"+std::string(fg.generated?"true":"false")+
                ",\"fg_frame\":"+std::to_string(fg.frame)+
                ",\"display_epoch\":"+std::to_string(source?source->frame_outputs.display_epoch:0)+
                ",\"display_source\":"+std::to_string(source?source->frame_outputs.display_source:0)+
                ",\"sealed_early\":"+std::to_string(source?source->frame_outputs.sealed_early:0)+
                ",\"early_source_b\":"+std::to_string(source?source->frame_outputs.early_sources[1]:0)+
                ",\"sealed_source_b\":"+std::to_string(source?source->frame_outputs.sealed_sources[1]:0)+
                ",\"available_slots\":"+std::to_string(output_status.audience)+
                ",\"player_available_slots\":"+std::to_string(output_status.display)+
                ",\"native_fallback_slots\":"+std::to_string(requested&~output_status.audience)+
                ",\"source_calls\":"+std::to_string(source_calls.load())+",\"active_features\":"+std::to_string(feature_parameters.size())+
                ",\"host_completed\":"+std::to_string(source?source->completed:0),true);
            previous_requested=requested;previous_available=output_status.audience;previous_player=output_status.display;
        }
        return current_status;
    };
    const auto screenshot_status=[](dual_nr_audience_pair& pair,unsigned selection,const comparison_output_status& current) {
        pair.unavailable_mask=current.missing_output_sides(selection,true);
        pair.pending_mask=0;
        for(unsigned side=0;side<2;++side) {
            const auto slots=comparison_plugin_mask(selection,1u<<side);
            const auto slot=comparison_plugin_slot(selection,side);
            if((pair.unavailable_mask&(1u<<side)) && (current.display&slots) && slot>=0 &&
                current.state(static_cast<unsigned>(slot),true)!=lane_output_state::error)
                pair.pending_mask|=1u<<side;
        }
    };
    auto native=[&] {
        const auto current=status(0);
        dual_nr_audience_pair pair;
        {std::scoped_lock display_lock(ngx_source::display_mutex);
            const auto& settings=ngx_source::display;
            pair.mode=ngx_source::DisplayMode(settings.mode);pair.wipe=settings.wipe;pair.crop=settings.crop;
            screenshot_status(pair,settings.pair,current);
        }
        // This ID tracks publications, not host evaluations; no synthetic
        // plugin input, reset, or GPU readback is needed for a loading screen.
        static std::uint64_t native_serial=0;pair.serial=++native_serial;
        return draw && draw(data,pair);
    };
    if(!enabled || close_requested){status(output_status.display);return false;}
    if(!ngx_source::replace_evaluation || !ngx_source::lane_count || !source || !received)return native();
    try {
        // A current pair may already contain an independent native branch for
        // a lane that produced no plugin output. Keep that image; the player's
        // laid-out final surface is only used where no current image exists.
        constexpr unsigned wanted=3u;
        if(post_effects) {
            auto shape=final.serial?final.surfaces[0].resource()->GetDesc():source->published_shape;
            if(shape.Dimension==D3D12_RESOURCE_DIMENSION_UNKNOWN){status(0);return native();}
            shape.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
            auto& output=source->post_effects_audience;output.Initialize(source->device.Get());
            if(source->audience.Initialize(source->device.Get(),output.ready.Get(),device,context,shape))
                WriteRecord("audience_producer_fence",",\"post_effects\":true,\"fence\":"+std::to_string(reinterpret_cast<uintptr_t>(output.ready.Get())),true);
            if(!output.Publish(source->device.Get(),source->source_queue.Get(),source->audience,
                final,source->completed_display,late,wanted)){status(0);return native();}
        } else {
            if(source->published_shape.Dimension==D3D12_RESOURCE_DIMENSION_UNKNOWN){status(0);return native();}
            if(source->audience.Initialize(source->device.Get(),source->consumed.Get(),device,context,source->published_shape))
                WriteRecord("audience_producer_fence",",\"post_effects\":false,\"fence\":"+std::to_string(reinterpret_cast<uintptr_t>(source->consumed.Get())),true);
            source->audience.pair.available_mask=wanted&source->audience.frame_mask;
        }
        auto& pair=source->audience.pair;
        const unsigned missing=wanted&~pair.available_mask;
        const auto physical_missing=twinmeleon::comparison_plugin_mask(source->completed_display.pair,missing);
        const auto current=status(received&~physical_missing);
        screenshot_status(pair,source->completed_display.pair,current);
        if(source->audience.Draw(data,draw))return true;
        status(0);return native();
    } catch(const std::runtime_error& error) {
        health.failed=true;health.error=error.what();error_slots=requested;
        audience_status_failed=requested;audience_status_error=error.what();
        Write("audience_error",",\"detail\":"+JsonString(error.what()));
        reshade::log::message(reshade::log::level::error,error.what());
        status(0);return native();
    }
}
