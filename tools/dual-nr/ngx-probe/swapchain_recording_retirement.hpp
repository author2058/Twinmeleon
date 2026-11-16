#pragma once
// Included after Retire(). This interface owns all recording-version leases;
// callers supply the old public swap-chain buffers rather than clearing fields.
inline std::string RetireBackBuffers(std::span<ID3D12Resource* const> buffers) {
    if(buffers.empty())return {};
    std::scoped_lock submission_lock(submission_mutex);
    if(auto error=twinmeleon::downstream_replay::retire_swapchain_buffers(buffers);!error.empty())return error;
    Retire();
    unsigned references=0,tapes=0;
    const auto matches=[&](ID3D12Resource* resource){return std::find(buffers.begin(),buffers.end(),resource)!=buffers.end();};
    const auto retire_tape=[&](const std::shared_ptr<ngx_command_tape::Tape>& tape){
        if(tape && ngx_command_tape::RetireCompletedResources(*tape,buffers))++tapes;
    };
    {
        std::scoped_lock registry_lock(registry_mutex);
        for(const auto& [source,state]:registry) {
            retire_tape(state->tape);
            for(const auto& recording:state->recordings)retire_tape(recording->captured);
            references+=static_cast<unsigned>(std::erase_if(state->resources,[&](const auto& entry){return matches(entry.second.resource.Get());}));
            for(auto& segment:state->segments) {
                retire_tape(segment.prefix_tape);
                if(segment.recording)retire_tape(segment.recording->captured);
                references+=static_cast<unsigned>(std::erase_if(segment.prefix_states,[&](const auto& value){return matches(value.resource.Get());}));
                for(auto& value:segment.inputs)if(value && matches(value.Get())){value.Reset();++references;}
            }
        }
    }
    for(auto* buffer:buffers)ForgetResource(buffer);
    twinmeleon::logging::Checkpoint(twinmeleon::logging::Level::info,
        "{\"event\":\"swapchain_recording_references\",\"released_backbuffers\":"+std::to_string(references)+
        ",\"retired_captured_tapes\":"+std::to_string(tapes)+"}");
    return {};
}
