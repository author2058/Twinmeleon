#include "jitter_calibration.hpp"
#include <cstdio>
#include <fstream>
#include <sstream>

namespace twinmeleon
{
void jitter_calibration::set_enabled(bool value)
{
    if(enabled_==value) return;
    enabled_=value; ++work_generation_;
    phase_=rule_.candidate.binding.bytes>=8 && rule_.improvement>=0.01F?phase::ready:phase::idle;
    automatic_attempted_=phase_==phase::ready;
    snapshot_valid_=result_valid_=previous_valid_=false;
    if(value) status_=phase_==phase::ready?"Constant jitter: saved locator ready.":
        "Constant jitter enabled: waiting for a valid A/B pair; zero until calibrated.";
}
std::unique_ptr<jitter_calibration> jitter_calibration::worker_copy()
{
    auto worker=std::make_unique<jitter_calibration>(api_,limits_);
    worker->bindings_=bindings_; worker->candidates_=candidates_;
    worker->snapshots_=std::move(snapshots_); worker->sample_frames_=sample_frames_;
    worker->width_=width_; worker->height_=height_; worker->sidecar_=sidecar_;
    worker->input_checkpoint_=input_checkpoint_; worker->rule_=rule_;
    return worker;
}
void jitter_calibration::queue_discovery(std::uint32_t width,std::uint32_t height)
{
    width_=width; height_=height;
    auto worker=worker_copy();
    work_.push_back({work_generation_,std::async(std::launch::async,
        [worker=std::move(worker)]() mutable {
            if(worker->save_constant_report()) worker->discover_candidates(worker->width_,worker->height_);
            if(worker->phase_!=phase::failed && !worker->candidates_.empty()) worker->phase_=phase::scoring;
            return std::move(worker);
        })});
    phase_=phase::analysing;
    status_="Constant jitter: analysing constant samples in background; zero until ready.";
}
void jitter_calibration::queue_finish(std::span<const jitter_temporal_score> scores)
{
    auto worker=worker_copy();
    std::vector<jitter_temporal_score> owned(scores.begin(),scores.end());
    work_.push_back({work_generation_,std::async(std::launch::async,
        [worker=std::move(worker),scores=std::move(owned)]() mutable {
            worker->finish_calibration(scores); return std::move(worker);
        })});
    phase_=phase::saving;
    status_="Constant jitter: selecting signs and saving in background; zero until ready.";
}
void jitter_calibration::poll_calibration()
{
    for(auto it=work_.begin();it!=work_.end();)
    {
        if(it->result.wait_for(std::chrono::seconds(0))!=std::future_status::ready) { ++it; continue; }
        auto completed=it->result.get(); // Unexpected worker exceptions propagate, never become "not ready".
        if(it->generation==work_generation_ && enabled_)
        {
            phase_=completed->phase_; rule_=completed->rule_; status_=std::move(completed->status_);
            candidates_=std::move(completed->candidates_); snapshots_=std::move(completed->snapshots_);
        }
        it=work_.erase(it);
    }
}
void jitter_calibration::reset_calibration(const std::wstring &path)
{
    ++work_generation_; rule_={};
    sidecar_=path.empty()?std::wstring{}:path+L".jitter.ini";
    phase_=phase::idle; snapshot_valid_=previous_valid_=result_valid_=false;
    automatic_attempted_=false; packed_bytes_=0; input_checkpoint_=false;
    status_="Constant jitter: not calibrated; zero compensation.";
    load_rule();
}
bool jitter_calibration::arm_calibration()
{
    if(!enabled_ || busy()) return false;
    ++work_generation_;
    automatic_attempted_=true; input_checkpoint_=false;
    phase_=phase::sampling; sample_count_=scored_frames_=0;
    packed_bytes_=0; width_=height_=0; bindings_.clear(); candidates_.clear();
    snapshots_={}; sample_frames_={};
    previous_valid_=snapshot_valid_=result_valid_=false; evaluated_frame_=UINT64_MAX;
    status_="Constant jitter: sampling 3 actual constant frames; keep camera still.";
    return true;
}
void jitter_calibration::discover_candidates(std::uint32_t width, std::uint32_t height)
{
    candidates_=discover_jitter_constants(bindings_,snapshots_,width,height);
    if(candidates_.empty())
    {
        rule_={};
        phase_=phase::idle;
        status_="Constant jitter: no varying subpixel float2 candidate from "+
            std::to_string(bindings_.size())+" bindings; zero compensation.";
        save_rule();
    }
}
bool jitter_calibration::busy() const noexcept
{
    return enabled_ && (phase_==phase::sampling || phase_==phase::analysing ||
        phase_==phase::scoring || phase_==phase::retiring || phase_==phase::saving);
}
void jitter_calibration::fail(const char *step, HRESULT error)
{
    char text[240];
    sprintf_s(text,"Constant jitter FAILED: %s (HRESULT 0x%08lx); zero compensation.",
        step,static_cast<unsigned long>(error));
    status_=text; phase_=phase::failed; snapshot_valid_=result_valid_=false;
    OutputDebugStringA(text);
}
void jitter_calibration::finish_calibration(std::span<const jitter_temporal_score> scores)
{
    float improvement=0; const UINT best=best_jitter_variant(scores,improvement);
    // A provisional 1% temporal benefit, not the old single-frame A/B threshold.
    // The raw zero/best errors are kept in the report so this is falsifiable.
    const bool useful=best!=0 && improvement>=0.01F;
    phase_=useful?phase::ready:phase::idle; packed_bytes_=0;
    if(useful)
    {
        const UINT signs=(best-1)%4;
        rule_={candidates_[(best-1)/4],(signs&1)!=0,(signs&2)!=0,improvement};
        const auto &c=rule_.candidate;
        status_="Constant jitter READY: stage "+std::to_string(c.binding.stage)+" b"+std::to_string(c.binding.slot)+
            " relative byte "+std::to_string(c.byte_offset)+", encoding "+
            std::to_string(static_cast<UINT>(c.encoding))+", signs "+(rule_.flip_x?"-":"+")+
            (rule_.flip_y?"-":"+")+", checkpoint "+(input_checkpoint_?"pre-A bindings":"image A")+
            ", temporal improvement "+std::to_string(improvement*100)+"%.";
    }
    else { rule_={}; status_="Constant jitter: no proven temporal benefit; zero compensation. Best improvement "+std::to_string(improvement*100)+"%."; }
    if(!sidecar_.empty())
    {
        std::ofstream report(sidecar_+L".scores.txt",std::ios::binary);
        report<<"# UTF-8, scalar temporal errors; variant 0 is Zero\n";
        for(std::size_t i=0;i<scores.size();++i)
        {
            report<<i<<" error="<<scores[i].error<<" frames="<<scores[i].frames;
            if(i!=0)
            {
                const auto &c=candidates_[(i-1)/4];
                report<<" stage="<<c.binding.stage<<" slot="<<c.binding.slot<<" byte="<<c.binding.first_byte+c.byte_offset
                    <<" encoding="<<static_cast<UINT>(c.encoding)<<" signs="<<(i-1)%4;
                const auto pair=jitter_read_pair(snapshots_[2],c.binding.packed_byte+c.byte_offset);
                report<<" sampled_x="<<pair[0]<<" sampled_y="<<pair[1];
            }
            report<<'\n';
        }
        report.flush(); if(!report) { fail("scalar report write",HRESULT_FROM_WIN32(ERROR_WRITE_FAULT)); return; }
    }
    save_rule();
}
bool jitter_calibration::save_constant_report()
{
    if(sidecar_.empty()) return true;
    std::ofstream report(sidecar_+L".constants.txt",std::ios::binary);
    report<<"# UTF-8; finite constant metadata, no image data\nframes="<<sample_frames_[0]<<','
        <<sample_frames_[1]<<','<<sample_frames_[2]<<" input="<<width_<<'x'<<height_<<'\n';
    for(const auto &b:bindings_)
    {
        UINT present=0,varying=0;
        std::array<UINT,3> present_per_frame={};
        std::ostringstream values;
        for(UINT offset=0;offset+4<=b.bytes;offset+=4)
        {
            std::array<float,3> v={}; bool valid=true;
            for(UINT frame=0;frame<3;++frame)
            {
                const auto address=b.packed_byte+offset;
                if(address+4>snapshots_[frame].size()) { valid=false; break; }
                std::memcpy(&v[frame],snapshots_[frame].data()+address,4);
                if(std::isfinite(v[frame])) ++present_per_frame[frame];
                valid=valid && std::isfinite(v[frame]);
            }
            if(!valid) continue;
            ++present;
            if(v[0]!=v[1] || v[0]!=v[2])
            { ++varying; values<<" byte="<<offset<<" values="<<v[0]<<','<<v[1]<<','<<v[2]<<'\n'; }
        }
        report<<"stage="<<b.stage<<" slot="<<b.slot<<" bytes="<<b.bytes<<" shader="<<b.shader_identity
            <<" finite_per_frame="<<present_per_frame[0]<<','<<present_per_frame[1]<<','<<present_per_frame[2]
            <<" finite_in_3="<<present<<" varying="<<varying<<'\n'<<values.str();
    }
    report.flush();
    if(!report) { fail("constant metadata report write",HRESULT_FROM_WIN32(ERROR_WRITE_FAULT)); return false; }
    return true;
}
bool jitter_calibration::save_rule()
{
    if(sidecar_.empty()) return true;
    std::ofstream file(sidecar_,std::ios::binary);
    const auto &c=rule_.candidate;
    file<<"# UTF-8 without BOM; actual constant locator, not image offset\napi="<<api_<<"\n"
        <<"enabled="<<(phase_==phase::ready?1:0)<<"\nstage="<<c.binding.stage<<"\nslot="<<c.binding.slot
        <<"\nfirst_byte="<<c.binding.first_byte<<"\nbytes="<<c.binding.bytes<<"\nbyte_offset="<<c.byte_offset
        <<"\nencoding="<<static_cast<UINT>(c.encoding)<<"\nflip_x="<<rule_.flip_x<<"\nflip_y="<<rule_.flip_y
        <<"\nimprovement="<<rule_.improvement<<"\ninput_checkpoint="<<input_checkpoint_
        <<"\nshader_identity="<<c.binding.shader_identity<<'\n';
    file.flush(); if(!file) { fail("locator save",HRESULT_FROM_WIN32(ERROR_WRITE_FAULT)); return false; }
    return true;
}
void jitter_calibration::load_rule()
{
    if(sidecar_.empty()) return;
    if(GetFileAttributesW(sidecar_.c_str())==INVALID_FILE_ATTRIBUTES)
    {
        const auto error=GetLastError();
        if(error!=ERROR_FILE_NOT_FOUND && error!=ERROR_PATH_NOT_FOUND) fail("locator attributes",HRESULT_FROM_WIN32(error));
        return;
    }
    std::ifstream file(sidecar_,std::ios::binary); std::string line,api; UINT enabled=0,encoding=0;
    jitter_constant_rule loaded={}; UINT fields=0;
    while(std::getline(file,line))
    {
        if(line.empty() || line[0]=='#') continue;
        const auto equals=line.find('='); if(equals==std::string::npos) { fail("locator syntax",E_INVALIDARG); return; }
        const auto key=line.substr(0,equals),value=line.substr(equals+1);
        if(key=="api") { api=value; ++fields; continue; }
        std::istringstream parser(value);
        if(key=="enabled") parser>>enabled;
        else if(key=="stage") parser>>loaded.candidate.binding.stage;
        else if(key=="slot") parser>>loaded.candidate.binding.slot;
        else if(key=="first_byte") parser>>loaded.candidate.binding.first_byte;
        else if(key=="bytes") parser>>loaded.candidate.binding.bytes;
        else if(key=="byte_offset") parser>>loaded.candidate.byte_offset;
        else if(key=="encoding") parser>>encoding;
        else if(key=="flip_x") parser>>loaded.flip_x;
        else if(key=="flip_y") parser>>loaded.flip_y;
        else if(key=="improvement") parser>>loaded.improvement;
        else if(key=="input_checkpoint") parser>>input_checkpoint_;
        else if(key=="shader_identity") parser>>loaded.candidate.binding.shader_identity;
        else { fail("unknown locator field",E_INVALIDARG); return; }
        if(!parser || parser.peek()!=EOF) { fail("locator numeric field",E_INVALIDARG); return; } ++fields;
    }
    const auto &c=loaded.candidate;
    if(file.bad() || (fields!=11 && fields!=12 && fields!=13) || api!=api_ || enabled>1 || encoding>2 ||
        !std::isfinite(loaded.improvement) || (enabled && (c.binding.stage>=limits_.stages || c.binding.slot>=limits_.slots ||
        c.binding.first_byte%limits_.range_alignment!=0 || c.byte_offset%4!=0 || c.binding.bytes>limits_.maximum_bytes ||
        c.binding.first_byte>limits_.maximum_bytes || c.byte_offset>c.binding.bytes || c.binding.bytes-c.byte_offset<8)))
    { fail("locator contract",E_INVALIDARG); return; }
    loaded.candidate.encoding=static_cast<jitter_encoding>(encoding); rule_=loaded;
    automatic_attempted_=true;
    if(enabled) { phase_=phase::ready; packed_bytes_=0; status_="Constant jitter: saved game-variable locator loaded."; }
}
} // namespace twinmeleon
