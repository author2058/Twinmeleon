// Included outside the anonymous namespace; these operations share State's
// existing lock and do not change the game's render or plugin lifecycle.
std::string request_pixel_capture(const std::wstring& configuration) {
    if(!publishing())throw std::runtime_error("Enable output with game effects before collecting images.");
    const auto config=pixel_capture::read(configuration);
    auto& s=state();std::scoped_lock lock(s.mutex);
    if(!s.failure.empty())throw std::runtime_error("Image output has stopped: "+s.failure);
    if(!s.directory.empty())throw std::runtime_error("A pixel capture or startup diagnostic is already active.");
    const auto directory=pixel_capture::begin(config);
    s.directory=directory;s.manual_capture=true;s.captured=false;
    s.wait_capture_ready=true;s.capture_ready_seen=true;
    s.started=GetTickCount64();s.after=0;s.capture_target=config.frames;s.capture_count=0;
    s.unequal_capture_frames={};s.capture_maximum={};
    s.capture_receipt={pixel_capture::utf8(directory),{},0,config.frames,true,false};
    return pixel_capture::utf8(directory);
}
pixel_capture_receipt read_pixel_capture_receipt() {
    auto& s=state();std::scoped_lock lock(s.mutex);auto result=s.capture_receipt;
    if(result.active){result.completed=s.capture_count;if(!s.failure.empty()){result.active=false;result.error=s.failure;}}
    return result;
}
