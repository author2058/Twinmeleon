// Explicit finite diagnostics only. Ordinary G3 publishing never reads pixels
// to the CPU. Every comparison uses the actual final surface of this source.
void capture(State &s, ID3D12Resource *backbuffer,final_boundary boundary) {
    if(s.wait_capture_ready && !s.capture_ready_seen) {
        if(!std::filesystem::exists(s.directory / "capture-ready.json"))return;
        s.capture_ready_seen=true;
    }
    // These readback commands belong to the diagnostic, not the game's tape.
    const public_observation_scope observation;
    Check(s.queue->GetDevice(IID_PPV_ARGS(&s.device)), "Downstream readback queue device facade");
    ComPtr<ID3D12CommandAllocator> allocator; ComPtr<ID3D12GraphicsCommandList> commands; ComPtr<ID3D12Fence> fence;
    Check(s.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)), "Downstream pixel allocator");
    Check(s.device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&commands)), "Downstream pixel commands");
    Readback reference; std::array<Readback,2> outputs;
    // Owned late writeback restores the native surface but is intentionally
    // outside the private command tape. Read its actual submitted queue state.
    const auto reference_state=deferred_commands_enabled.load(std::memory_order_relaxed)?
        native_state(s,backbuffer,0):known(s,backbuffer);
    s.event("\"event\":\"pixel_reference_state\",\"source\":"+std::to_string(s.source)+
        ",\"submitted_state\":"+std::to_string(reference_state)+",\"replay_catalog_state\":"+std::to_string(known(s,backbuffer)));
    reference.Record(s.device.Get(), commands.Get(), backbuffer, reference_state);
    for (unsigned branch = 0; branch < s.branches.size(); ++branch) {
        auto &w = s.branches[branch];
        const auto found = w.images.find(backbuffer);
        if (found == w.images.end()) throw std::runtime_error("Actual presented buffer was not reached by downstream side=" + std::to_string(branch));
        const auto surface=found->second.publish();
        outputs[branch].Record(s.device.Get(),commands.Get(),surface.resource().Get(),surface.state());
    }
    Check(commands->Close(), "Downstream pixel close");
    ID3D12CommandList *submitted[] = {commands.Get()}; s.queue->ExecuteCommandLists(1, submitted);
    Check(s.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "Downstream pixel fence");
    Check(s.queue->Signal(fence.Get(), 1), "Downstream pixel signal");
    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!event) throw std::runtime_error("Downstream pixel event creation failed");
    struct Close { HANDLE event; ~Close() { CloseHandle(event); } } close{event};
    ngx_host::WaitFence(fence.Get(), 1, event, GetTickCount64() + 15000);
    if(s.capture_stages && !s.capture_count)write_stage_pixels(s);
    const auto first = reference.Read();
    const auto shape = backbuffer->GetDesc();
    if(!s.capture_count) {
        std::ofstream native_file(s.directory / "native.bin", std::ios::binary);
        native_file.exceptions(std::ios::failbit | std::ios::badbit);
        native_file.write(reinterpret_cast<const char *>(first.data()), first.size());
    }
    FILETIME recorded{};GetSystemTimePreciseAsFileTime(&recorded);
    const auto timestamp=(static_cast<UINT64>(recorded.dwHighDateTime)<<32)|recorded.dwLowDateTime;
    std::ostringstream sample;
    sample << std::setprecision(17) << "{\"source\":" << s.source << ",\"epoch\":" << s.epoch << ",\"serial\":" << s.serial
        << ",\"recorded_filetime_utc\":" << timestamp << ",\"sample_count\":" << s.capture_count+1 << ",\"sample_target\":" << s.capture_target
        << ",\"width\":" << shape.Width << ",\"height\":" << shape.Height << ",\"format\":" << shape.Format
        << ",\"queues\":" << (s.queue?1:0) << ",\"presentation_queue_handoffs_total\":" << s.presentation_handoff_value
        << ",\"recording_threads\":" << s.threads.size()
        << ",\"original_operations\":true,\"game_final_surface\":true,\"actual_presented_buffer\":" << (boundary==final_boundary::runtime_overlay?"true":"false")
        << ",\"reference_independent_of_replay\":" << (defer_present_finish.load(std::memory_order_relaxed)?"false":"true")
        << ",\"reference_boundary\":\"" << (boundary==final_boundary::application_present?"application_present_before_fg":"runtime_overlay_after_effects")
        << "\",\"capture_ready_gate\":" << (s.wait_capture_ready?"true":"false")
        << ",\"raw_sample_index\":1,\"seeds\":" << s.seed_points.size() << ",\"branches\":[";
    for (unsigned branch = 0; branch < s.branches.size(); ++branch) {
        const auto bytes = outputs[branch].Read(); const auto &w = s.branches[branch];
        const auto metrics = ngx_pixels::Compare(first, bytes, shape.Format, static_cast<UINT>(reference.row_bytes / shape.Width));
        if(metrics.unequal_bytes)++s.unequal_capture_frames[branch];
        s.capture_maximum[branch]=std::max(s.capture_maximum[branch],metrics.maximum);
        if(!s.capture_count) {
            std::ofstream file(s.directory / ("replayed-" + std::to_string(branch) + ".bin"), std::ios::binary);
            file.exceptions(std::ios::failbit | std::ios::badbit); file.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
        }
        if (branch) sample << ',';
        sample << "{\"side\":" << branch << ",\"host_lane\":" << w.host_lane << ",\"draws\":" << w.draws
            << ",\"dispatches\":" << w.dispatches << ",\"indirects\":" << w.indirects << ",\"copies\":" << w.copies << ",\"clears\":" << w.clears << ",\"resources\":" << w.images.size()
            << ",\"unequal_bytes\":" << metrics.unequal_bytes << ",\"unequal_pixels\":" << metrics.unequal_pixels
            << ",\"max_absolute\":" << metrics.maximum << ",\"mean_absolute\":" << (metrics.components ? metrics.total / metrics.components : 0)
            << ",\"unequal_frames\":" << s.unequal_capture_frames[branch] << ",\"all_samples_equal\":" << (s.unequal_capture_frames[branch]?"false":"true")
            << ",\"all_samples_max_absolute\":" << s.capture_maximum[branch] << '}';
    }
    sample << "]}\n";
    std::ofstream sequence(s.directory / "frames.jsonl",std::ios::binary|std::ios::app);
    sequence.exceptions(std::ios::failbit|std::ios::badbit);sequence << sample.str();
    if(!s.capture_count) {
        std::ofstream first_sample(s.directory / "first-frame.json",std::ios::binary);
        first_sample.exceptions(std::ios::failbit|std::ios::badbit);first_sample << sample.str();
    }
    s.captured=++s.capture_count>=s.capture_target;
    if(s.captured) {
        std::ofstream result(s.directory / "result.json",std::ios::binary);
        result.exceptions(std::ios::failbit|std::ios::badbit);result << sample.str();
        if(s.manual_capture){
            logging::Write(logging::Level::info,"Pixel capture completed: "+pixel_capture::utf8(s.directory));
            s.release_manual_capture();
        }
    }
}
