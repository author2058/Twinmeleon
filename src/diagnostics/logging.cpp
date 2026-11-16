#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define SPDLOG_USE_STD_FORMAT
#define SPDLOG_WCHAR_FILENAMES
#include "logging.hpp"
#include "../core/build_identity.hpp"
#include "../installation/product_paths.hpp"
#include <spdlog/async_logger.h>
#include <spdlog/details/thread_pool.h>
#include <spdlog/details/periodic_worker.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <algorithm>
#include <atomic>
#include <fstream>
#include <format>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <vector>

namespace twinmeleon::logging {
namespace {
constexpr std::string_view names[] = {"trace","debug","info","warn","error","critical","off"};
std::atomic<Level> level{Level::info};
std::atomic<TraceGate> trace_gate{};
std::atomic<TraceNotice> trace_notice{};
std::atomic<bool> error_reported{};
ErrorReporter error_reporter = nullptr;
std::atomic<unsigned long long> sequence{};
std::mutex state_mutex;
std::mutex configuration_mutex;
std::filesystem::path directory, file;
std::atomic<bool> initialized = false;
// Trivially destructible: public hooks may read this during DLL process detach.
// An ordinary CLI has no CaptureConsole and retains its standard stream output.
constinit std::atomic<bool> console_available{true};
void Report(const std::string& message) noexcept {
    if(error_reported.exchange(true)) return;
    OutputDebugStringA(("Twinmeleon logging: "+message+"\n").c_str());
    if(error_reporter) error_reporter(message.c_str());
}
std::string Escape(std::string_view value) {
    std::string out;
    for(const unsigned char ch : value) {
        if(ch=='"' || ch=='\\') {out+='\\';out+=static_cast<char>(ch);}
        else if(ch<32) out+=std::format("\\u{:04x}",ch);
        else out+=static_cast<char>(ch);
    }
    return out;
}
std::wstring Session(DWORD pid) {
    FILETIME created{},ended{},kernel{},user{};
    const bool self=pid==GetCurrentProcessId();
    const auto process=self?GetCurrentProcess():OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if(!process) throw std::runtime_error("source process identity win32="+std::to_string(GetLastError()));
    const bool valid=GetProcessTimes(process,&created,&ended,&kernel,&user)!=FALSE;
    const auto error=GetLastError();if(!self)CloseHandle(process);
    if(!valid) throw std::runtime_error("source creation time win32="+std::to_string(error));
    return std::to_wstring(pid)+L"-"+std::to_wstring((static_cast<uint64_t>(created.dwHighDateTime)<<32)|created.dwLowDateTime);
}
uint64_t DirectoryKey(const std::filesystem::path& path) {
    uint64_t key=14695981039346656037ULL;
    for(const auto ch:path.native()){key^=static_cast<uint64_t>(towlower(ch));key*=1099511628211ULL;}
    return key;
}
// The named mutex serializes only the logging workers, never render callers.
// The shared size counter avoids a directory scan for each record.
class ManagedSink final : public spdlog::sinks::base_sink<std::mutex> {
    std::shared_ptr<spdlog::sinks::rotating_file_sink_mt> sink_;
    std::filesystem::path root_,path_,archive_;
    HANDLE mutex_=nullptr,mapping_=nullptr;
    struct DiskState {uint64_t bytes;};
    DiskState* disk_=nullptr;
    uint64_t current_=0;
    bool trace_only_=false;
    size_t archives_=1;
    std::atomic<size_t> rejected_{};
    struct Lock {
        HANDLE handle;
        explicit Lock(HANDLE h):handle(h){const auto r=WaitForSingleObject(h,INFINITE);if(r!=WAIT_OBJECT_0&&r!=WAIT_ABANDONED)throw std::runtime_error("log directory mutex wait failed");}
        ~Lock(){ReleaseMutex(handle);}
    };
    uint64_t Size(const std::filesystem::path& path) {
        std::error_code ec;const auto size=std::filesystem::file_size(path,ec);return ec?0:size;
    }
    void Prune(uint64_t extra) {
        struct Entry{std::filesystem::path path;std::filesystem::file_time_type time;uint64_t size;};
        std::vector<Entry> files;uint64_t total=0;
        for(const auto& item:std::filesystem::directory_iterator(root_)) {
            const auto name=item.path().filename().native();
            if(!item.is_regular_file() || !name.starts_with(L"twmn-") || item.path().extension()!=L".jsonl")continue;
            const auto bytes=item.file_size();total+=bytes;files.push_back({item.path(),item.last_write_time(),bytes});
        }
        // Other workers may have bytes in stdio buffers. Do not replace the
        // shared committed count with the smaller on-disk observation.
        total=std::max(total,disk_->bytes);
        std::sort(files.begin(),files.end(),[](const auto& a,const auto& b){return a.time<b.time;});
        for(const auto& item:files) {
            if(total+extra<=directory_bytes)break;
            if(item.path==path_ || item.path==archive_)continue;
            // Windows refuses deleting another logger's open base file. Closed
            // archives are eligible; the shared mutex protects their rotations.
            std::error_code ec;
            if(std::filesystem::remove(item.path,ec))total-=item.size;
        }
        disk_->bytes=total;
    }
protected:
    void sink_it_(const spdlog::details::log_msg& message) override {
        if((message.level==spdlog::level::trace)!=trace_only_)return;
        const auto bytes=message.payload.size()+1;
        if(bytes>file_bytes){++rejected_;Report("single record exceeds 1000000 bytes; record omitted");return;}
        Lock lock(mutex_);
        if(!sink_){Open();current_=Size(path_);}
        const bool rotate=current_+bytes>file_bytes;
        const auto retired=rotate?Size(archive_):0;
        if(disk_->bytes+bytes-retired>directory_bytes)Prune(bytes>retired?bytes-retired:0);
        if(disk_->bytes+bytes-retired>directory_bytes){++rejected_;Report("managed log directory is full; record omitted");return;}
        sink_->log(message);
        disk_->bytes=disk_->bytes+bytes-retired;
        current_=rotate?bytes:current_+bytes;
    }
    void flush_() override {Lock lock(mutex_);if(sink_)sink_->flush();}
    void Open() {
        sink_=std::make_shared<spdlog::sinks::rotating_file_sink_mt>(path_.wstring(),file_bytes,archives_,false);
        sink_->set_formatter(std::make_unique<spdlog::pattern_formatter>("%v",spdlog::pattern_time_type::utc,"\n"));
    }
public:
    // Whole records leave unused tails in each 1MB file. A capped 10MB trace
    // can therefore require more than ten files; adjacent full files together
    // exceed 1MB, so twenty archives retain the complete accepted trace.
    explicit ManagedSink(const std::filesystem::path& path,bool trace_only=false):root_(path.parent_path()),path_(path),archive_(path.parent_path()/(path.stem().native()+(trace_only?L".20.jsonl":L".1.jsonl"))),trace_only_(trace_only),archives_(trace_only?20:1) {
        const auto key=std::to_wstring(DirectoryKey(root_));
        mutex_=CreateMutexW(nullptr,FALSE,(L"Local\\Twinmeleon.LogDirectory."+key).c_str());
        if(!mutex_)throw std::runtime_error("log directory mutex create failed");
        mapping_=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(DiskState),(L"Local\\Twinmeleon.LogSize."+key).c_str());
        if(mapping_)disk_=static_cast<DiskState*>(MapViewOfFile(mapping_,FILE_MAP_ALL_ACCESS,0,0,sizeof(DiskState)));
        if(!disk_){CloseHandle(mutex_);if(mapping_)CloseHandle(mapping_);throw std::runtime_error("log directory size mapping failed");}
        try {
            Lock lock(mutex_);Prune(0);
            if(!trace_only_)Open();
            current_=Size(path_);
        } catch(...) {UnmapViewOfFile(disk_);CloseHandle(mapping_);CloseHandle(mutex_);throw;}
    }
    ~ManagedSink(){UnmapViewOfFile(disk_);CloseHandle(mapping_);CloseHandle(mutex_);}
    size_t Rejected()const noexcept{return rejected_.load();}
    bool Checkpoint(const spdlog::details::log_msg& message) {
        std::lock_guard guard(spdlog::sinks::base_sink<std::mutex>::mutex_);
        const auto before=rejected_.load();
        sink_it_(message);
        if(rejected_.load()!=before)return false;
        Lock disk_lock(mutex_);
        if(!sink_)return false;
        sink_->flush();
        const auto handle=CreateFileW(path_.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(handle==INVALID_HANDLE_VALUE)throw std::runtime_error("checkpoint log open win32="+std::to_string(GetLastError()));
        const auto result=FlushFileBuffers(handle);const auto error=result?ERROR_SUCCESS:GetLastError();CloseHandle(handle);
        if(!result)throw std::runtime_error("checkpoint log durable flush win32="+std::to_string(error));
        return true;
    }
};
struct State {
    std::shared_ptr<ManagedSink> sink;
    std::shared_ptr<ManagedSink> trace_sink;
    std::shared_ptr<spdlog::details::thread_pool> pool;
    std::shared_ptr<spdlog::async_logger> logger;
    std::unique_ptr<spdlog::details::periodic_worker> timer;
    std::filesystem::file_time_type config_time{};
    size_t reported_dropped=0;
};
// DLL teardown never joins workers under loader lock. The owner calls Shutdown
// outside it; process termination reclaims any still-live allocation.
std::shared_ptr<State>& Owner(){static auto* owner=new std::shared_ptr<State>;return *owner;}
std::shared_ptr<State> Get(){std::scoped_lock lock(state_mutex);return Owner();}
void Reload(const std::shared_ptr<State>& state) {
    const auto config=directory/L"Twinmeleon.Logging.ini";
    std::error_code ec;const auto time=std::filesystem::last_write_time(config,ec);
    if(ec || time==state->config_time)return;
    std::ifstream input(config,std::ios::binary);std::string text{std::istreambuf_iterator<char>(input),{}};
    if(input.bad())throw std::runtime_error("logging configuration read failed");
    // Machine contract: ASCII subset of UTF-8, no BOM, one level key.
    if(text.starts_with("\xef\xbb\xbf"))throw std::runtime_error("logging configuration requires UTF-8 without BOM");
    Level selected=Level::info;bool found=false;
    std::istringstream lines(text);std::string row;
    while(std::getline(lines,row)){if(!row.empty()&&row.back()=='\r')row.pop_back();if(row.empty()||row[0]=='#'||row[0]==';'||row[0]=='[')continue;if(!row.starts_with("level=")||!ParseLevel(std::string_view(row).substr(6),selected))throw std::runtime_error("invalid logging level; expected trace/debug/info/warn/error/critical/off");found=true;}
    if(!found)throw std::runtime_error("logging configuration has no level key");
    state->config_time=time;SetLevel(selected);
}
}
std::string_view Name(Level value) noexcept{return names[static_cast<unsigned>(value)];}
bool ParseLevel(std::string_view text,Level& result) noexcept {for(unsigned i=0;i<std::size(names);++i)if(text==names[i]){result=static_cast<Level>(i);return true;}return false;}
bool Configured() noexcept{return initialized;}
bool Enabled(Level value) noexcept{return !initialized || (value!=Level::off && static_cast<unsigned>(value)>=static_cast<unsigned>(level.load()));}
Level CurrentLevel() noexcept{return level.load();}
void SetLevel(Level value) noexcept {level=value;const auto state=Get();if(state)state->logger->set_level(static_cast<spdlog::level::level_enum>(value));}
void SetTraceGate(TraceGate gate,TraceNotice notice) noexcept{trace_gate=gate;trace_notice=notice;}
std::filesystem::path Directory(){std::scoped_lock lock(state_mutex);return directory;}
std::filesystem::path File(){std::scoped_lock lock(state_mutex);return file;}
bool Configure(const std::filesystem::path& root,std::string_view component,DWORD pid,ErrorReporter report,size_t queue_size) noexcept {
    std::scoped_lock configuration_lock(configuration_mutex);
    if(Configured())return Get()!=nullptr;
    error_reporter=report;
    try {
        directory=std::filesystem::absolute(root);std::filesystem::create_directories(directory);
        file=directory/(L"twmn-"+Session(pid?pid:GetCurrentProcessId())+L"-"+std::wstring(component.begin(),component.end())+L".jsonl");
        auto state=std::make_shared<State>();state->sink=std::make_shared<ManagedSink>(file);
        state->trace_sink=std::make_shared<ManagedSink>(file.parent_path()/(file.stem().native()+L".trace.jsonl"),true);
        state->pool=std::make_shared<spdlog::details::thread_pool>(queue_size,1);
        const spdlog::sinks_init_list sinks{state->sink,state->trace_sink};
        state->logger=std::make_shared<spdlog::async_logger>("twmn",sinks,state->pool,spdlog::async_overflow_policy::overrun_oldest);
        state->logger->set_error_handler([](const std::string& message){Report(message);});
        state->logger->set_level(static_cast<spdlog::level::level_enum>(level.load()));
        state->logger->flush_on(spdlog::level::err);
        {std::scoped_lock lock(state_mutex);Owner()=state;initialized=true;}
        const auto config=directory/L"Twinmeleon.Logging.ini";
        try {
            if(!std::filesystem::exists(config)){std::ofstream output(config,std::ios::binary);output<<"[Logging]\nlevel=info\n";if(!output)throw std::runtime_error("logging configuration create failed");}
            Reload(state);
        }catch(const std::exception& error){Report(error.what());}
        wchar_t trace[2]{};if(GetEnvironmentVariableW(L"TWINMELEON_NGX_TRACE",trace,2)==1&&trace[0]==L'1')SetLevel(Level::trace);
        state->timer=std::make_unique<spdlog::details::periodic_worker>([weak=std::weak_ptr<State>(state)]{
            if(const auto current=weak.lock()) {
                try {Reload(current);const auto dropped=current->pool->overrun_counter()+current->sink->Rejected()+current->trace_sink->Rejected();
                    if(dropped!=current->reported_dropped){current->reported_dropped=dropped;Write(Level::warn,"{\"event\":\"log_records_dropped\",\"records\":"+std::to_string(dropped)+",\"queue_capacity\":"+std::to_string(queue_records)+"}",false);}
                    current->logger->flush();
                }catch(const std::exception& error){Report(error.what());}
            }
        },std::chrono::seconds(1));
        Write(Level::info,"{\"event\":\"logging_started\",\"level\":\""+std::string(Name(level.load()))+"\",\"file_bytes\":1000000,\"directory_bytes\":20000000,\"queue_capacity\":2048}",false);
        if(const auto& identity=twinmeleon::build_identity::own())Write(Level::info,"{\"event\":\"build_identity\","+identity->log_fields()+"}",false);
        if(twinmeleon::build_identity::own())Write(Level::info,"{\"event\":\"product_version\",\"value\":\""+Escape(twinmeleon::build_identity::version_text(installation::runtime_root()))+"\"}",false);
        return true;
    }catch(const std::exception& error){initialized=true;Report(error.what());return false;}
}
std::filesystem::path DefaultDirectory(HMODULE module) {
    std::wstring path(32768,L'\0');const auto length=GetModuleFileNameW(module,path.data(),static_cast<DWORD>(path.size()));
    if(!length||length>=path.size())return {};path.resize(length);
    const auto root=std::filesystem::path(path).parent_path();
    // Reuse the session's already-established workspace; never execute plugins.
    std::ifstream config(installation::session_path(module),std::ios::binary);
    std::string row;while(std::getline(config,row))if(row.starts_with("workspace=")){
        if(!row.empty()&&row.back()=='\r')row.pop_back();const auto bytes=std::string_view(row).substr(10);
        const auto n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data(),static_cast<int>(bytes.size()),nullptr,0);
        if(n>0){std::wstring workspace(static_cast<size_t>(n),L'\0');MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data(),static_cast<int>(bytes.size()),workspace.data(),n);return std::filesystem::path(workspace)/L"logs";}
    }
    return root/L"TwinmeleonLogs";
}
Level EventLevel(std::string_view event) noexcept {
    if(event=="audience_fg_input_contract" || event=="audience_fg_summary" || event=="audience_fg_phase" || event=="audience_fg_pair_capture")return Level::info;
    if(event=="source_feature_released" || event=="source_feature_evaluated" || event=="source_feature_untracked" || event=="master_requested" || event=="lane_output_availability" || event=="lane_output_state" || event=="comparison_label_context" || event=="source_frame_generation" || event=="source_fg_input_rejected")return Level::info;
    if(event=="independent_scene_boundary" || event=="independent_scene_bootstrap" || event=="independent_scene_commands" || event=="independent_scene_native_seed")return Level::info;
    if(event=="gpu_shutdown_phase"||event=="gpu_shutdown_checkpoint"||event=="gpu_shutdown_first_submission")return Level::info;
    if(event=="host_graphics_api")return Level::info;
    if(event=="runtime_initialized" || event=="source_device_destroyed" || event=="swapchain_initialized" || event=="swapchain_recording_retired")return Level::info;
    if(event=="source_public_entry" || event=="source_public_forward")return Level::info;
    if(event=="workspace_change")return Level::info;
    if(event=="source_ngx_native_context")return Level::info;
    if(event=="source_shape_change")return Level::info;
    if(event=="source_queue_hook_enabled" || event=="source_application_queue_hook_enabled" || event=="host_source_feature_changed")return Level::info;
    if(event=="observation_copy_experiment" || event=="observation_copy_summary" || event=="host_observation_contract")return Level::info;
    if(event=="source_observation_inputs" || event=="host_observation_inputs")return Level::trace;
    if(event.starts_with("source_resource_audit_") && event!="source_resource_audit_contract")return Level::trace;
    if(event=="capture_failed"||event.find("error")!=std::string_view::npos||event.ends_with("_failed")||event.starts_with("device_removed_"))return Level::error;
    if(event=="trace_stopped"||event=="log_records_dropped")return Level::warn;
    constexpr std::string_view calls[]={"parameter_set","parameter_reset","parameter_snapshot","evaluate_begin","evaluate_end","native_evaluate","barrier","close","submit","reset_table","route_state","split","prefix_submit","boundary_state","expanded_submit","input_state","input_snapshot","native_output_snapshot","lane_output_selected","lane_output_passthrough","boundary_composition","frame_pair","host_return","source11_input_ready","source11_native_ready","source11_output_complete","late_frame","finish_present","native_ui","final_divider_settings","retired"};
    if(std::find(std::begin(calls),std::end(calls),event)!=std::end(calls))return Level::trace;
    constexpr std::string_view ordinary[]={"start","stop","diagnostic_session","session_selected","source_contract","managed_host_starting","managed_host_started","managed_host_stopped","runtime_destroy","runtime_session_retired","source_close","host_stage","host_shutdown","host_diagnostics","host_evaluate","host_output_evidence","logging_started","session_breadcrumb","native_log","capture_complete","host_prepare_started","host_resources_prepared","host_lane_prepared","host_lane_activated","host_bootstrap_discarded","host_prepare_activated","host_prepare_presents","host_lane_resources_retiring","host_resources_rebuilt","host_resources_rebound","host_resource_bank","native_ui_lane_ready"};
    if(std::find(std::begin(ordinary),std::end(ordinary),event)!=std::end(ordinary))return Level::info;
    if(event=="host_first_game_present" || event=="native_present_first_synchronized" || (event=="runtime_cost" || event=="composition_cost_shape"))return Level::info;
    if(event=="host_module_role" || event=="host_owned_runtime_configuration" || event=="host_source_ngx_caller" || event=="host_native_entry_alias" || event=="host_driver_shutdown_contract")return Level::info;
    if(event=="host_input_ownership" || event=="host_input_ownership_retired" || event=="host_ngx_replay_decision")return Level::info;
    if(event=="host_game_present" || event=="native_present_synchronized")return Level::trace;
    if(event=="host_first_synchronized" || event=="host_lane_synchronized" || event=="lane_input_contract" || event=="host_lane_contract" || event=="session_requested" || event=="session_apply_noop" || event=="session_startup_policy" || event=="session_applied" || event=="session_saved" || event=="session_exercise_stage" || event=="session_exercise_complete" || event=="host_prepare_capture" || event=="host_prepare_import" || event=="source_feature_created" || event=="source_first_native_evaluate")return Level::info;
    return Level::debug;
}
Level MessageLevel(std::string_view text) noexcept {
    auto at=text.find("\"event\"");if(at==std::string_view::npos)return Level::debug;
    at=text.find(':',at+7);if(at==std::string_view::npos)return Level::debug;
    at=text.find('"',at+1);if(at==std::string_view::npos)return Level::debug;
    const auto end=text.find('"',at+1);if(end==std::string_view::npos)return Level::debug;
    return EventLevel(text.substr(at+1,end-at-1));
}
namespace {
std::string EncodeRecord(Level value,std::string_view message) {
        while(!message.empty()&&(message.back()=='\r'||message.back()=='\n'))message.remove_suffix(1);
        SYSTEMTIME utc{};GetSystemTime(&utc);
        auto row=std::format("{{\"utc\":\"{:04}-{:02}-{:02}T{:02}:{:02}:{:02}.{:03}Z\",\"log_level\":\"{}\",\"log_pid\":{},\"log_sequence\":{}",utc.wYear,utc.wMonth,utc.wDay,utc.wHour,utc.wMinute,utc.wSecond,utc.wMilliseconds,Name(value),GetCurrentProcessId(),++sequence);
        if(message.starts_with('{')&&message.ends_with('}')){if(message.find("\"event\"")==std::string_view::npos)row+=",\"event\":\"log_message\"";if(message.size()>2)row+=","+std::string(message.substr(1,message.size()-2));row+='}';}
        else row+=",\"event\":\"log_message\",\"message\":\""+Escape(message)+"\"}";
        return row;
}
}
void Write(Level value,std::string_view message,bool trace_budget) noexcept {
    if(!Enabled(value))return;
    try {
        const auto state=Get();if(!state)return;
        const auto row=EncodeRecord(value,message);
        if(value==Level::trace&&trace_budget){const auto gate=trace_gate.load();if(gate&&!gate(row.size()+1)){if(const auto notice=trace_notice.load()){const auto fields=notice();if(!fields.empty())Write(Level::warn,"{\"event\":\"trace_stopped\""+fields+"}",false);}return;}}
        state->logger->log(static_cast<spdlog::level::level_enum>(value),"{}",row);
        if(value==Level::trace&&trace_budget){if(const auto notice=trace_notice.load()){const auto fields=notice();if(!fields.empty())Write(Level::warn,"{\"event\":\"trace_stopped\""+fields+"}",false);}}
    }catch(const std::exception& error){Report(error.what());}
}
bool Checkpoint(Level value,std::string_view message) noexcept {
    if(value==Level::trace || !Enabled(value))return false;
    try {
        const auto state=Get();if(!state)return false;
        const auto row=EncodeRecord(value,message);
        const spdlog::details::log_msg record({},static_cast<spdlog::level::level_enum>(value),row);
        return state->sink->Checkpoint(record);
    }catch(const std::exception& error){Report(error.what());return false;}
}
size_t Dropped() noexcept {const auto state=Get();return state?state->pool->overrun_counter()+state->sink->Rejected()+state->trace_sink->Rejected():0;}
void Flush() noexcept {const auto state=Get();if(state)state->logger->flush();}
void Shutdown() noexcept {
    std::scoped_lock configuration_lock(configuration_mutex);
    auto state=Get();if(!state){initialized=false;return;}
    state->timer.reset();
    const auto dropped=Dropped();if(dropped>state->reported_dropped)Write(Level::warn,"{\"event\":\"log_records_dropped\",\"records\":"+std::to_string(dropped)+"}",false);
    state->logger->flush();
    {std::scoped_lock lock(state_mutex);Owner().reset();initialized=false;}
    state.reset(); // Destruction drains the queue outside loader lock.
}
namespace {
auto& PartialRows() {
    // An injected DLL may create threads before the executable's CRT entry.
    // Construct allocating TLS only when that thread actually writes a log.
    thread_local std::map<LineBuffer*,std::string> rows;
    return rows;
}
}
void LineBuffer::Record(std::string_view message,Level value,bool trace_budget){Write(value,message,trace_budget);}
std::streamsize LineBuffer::xsputn(const char* text,std::streamsize count){auto& row=PartialRows()[this];for(std::streamsize i=0;i<count;++i){if(text[i]=='\n'){Record(row,MessageLevel(row));row.clear();}else row+=text[i];}return count;}
LineBuffer::int_type LineBuffer::overflow(int_type ch){if(!traits_type::eq_int_type(ch,traits_type::eof())){const auto c=traits_type::to_char_type(ch);xsputn(&c,1);}return traits_type::not_eof(ch);}
int LineBuffer::sync(){return 0;}
bool WriteStream(std::ostream& stream,std::string_view message,Level value,bool trace_budget){if(auto* buffer=dynamic_cast<LineBuffer*>(stream.rdbuf())){buffer->Record(message,value,trace_budget);return true;}return false;}
bool ConsoleAvailable() noexcept {return console_available.load(std::memory_order_acquire);}
CaptureConsole::CaptureConsole(){console_available.store(true,std::memory_order_release);}
void CaptureConsole::Start(){old_output_=std::cout.rdbuf(&output_);old_error_=std::cerr.rdbuf(&error_);}
CaptureConsole::~CaptureConsole(){console_available.store(false,std::memory_order_release);if(old_output_)std::cout.rdbuf(old_output_);if(old_error_)std::cerr.rdbuf(old_error_);Shutdown();}
}
