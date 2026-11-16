#include "../diagnostic_logging.hpp"
#include <iostream>
#include <thread>
#include <vector>
#include <stdexcept>
#include <fstream>
#include <chrono>

namespace diagnostics=twmn_diagnostics;
void Check(bool condition,const char* message) { if(!condition) throw std::runtime_error(message); }
void ResetLocal() {
    diagnostics::budget.local.totals=0; diagnostics::budget.local.stopped=0;
    diagnostics::budget.state=&diagnostics::budget.local; diagnostics::budget.reported=false;
    diagnostics::detailed=true;
}
uint64_t Totals() { return static_cast<uint64_t>(InterlockedCompareExchange64(&diagnostics::budget.state->totals,0,0)); }
unsigned Records() { return static_cast<unsigned>(Totals()>>32); }
unsigned Bytes() { return static_cast<unsigned>(Totals()); }
PROCESS_INFORMATION Child(DWORD source,const wchar_t* mode=L"") {
    wchar_t executable[32768]{}; Check(GetModuleFileNameW(nullptr,executable,32768)!=0,"Test executable identity failed");
    auto command=L"\""+std::wstring(executable)+L"\" --child "+std::to_wstring(source)+L" "+mode;
    STARTUPINFOW startup{sizeof(startup)}; PROCESS_INFORMATION process{};
    Sleep(500);
    Check(CreateProcessW(executable,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process)!=FALSE,"Trace child start failed");
    CloseHandle(process.hThread); return process;
}
void Finish(PROCESS_INFORMATION child) {
    Sleep(500);
    Check(WaitForSingleObject(child.hProcess,10000)==WAIT_OBJECT_0,"Trace child did not finish");
    DWORD result=0; Check(GetExitCodeProcess(child.hProcess,&result)!=FALSE && result==0,"Trace child failed");
    CloseHandle(child.hProcess);
}
std::string Read(const std::filesystem::path& file) {
    std::ifstream input(file,std::ios::binary);return {std::istreambuf_iterator<char>(input),{}};
}
void Framework() {
    namespace logging=twinmeleon::logging;
    const auto root=std::filesystem::temp_directory_path()/(L"TwinmeleonLoggingTest-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    diagnostics::Initialize();ResetLocal();
    Check(logging::Configure(root,"levels"),"Framework configure failed");
    Check(logging::CurrentLevel()==logging::Level::info,"Normal default is not Info");
    Check(logging::EventLevel("host_first_game_present")==logging::Level::info && logging::EventLevel("native_present_first_synchronized")==logging::Level::info,"First game Present synchronization must be visible in ordinary logs");
    Check(logging::EventLevel("host_game_present")==logging::Level::trace && logging::EventLevel("native_present_synchronized")==logging::Level::trace,"Per-frame Present synchronization must remain in the capped trace level");
    logging::Write(logging::Level::debug,"hidden-debug");logging::Write(logging::Level::trace,"hidden-trace");
    logging::Write(logging::Level::info,"normal-info");
    {std::ofstream config(root/L"Twinmeleon.Logging.ini",std::ios::binary|std::ios::trunc);config<<"level=debug\n";}
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));
    Check(logging::CurrentLevel()==logging::Level::debug,"Runtime configuration did not reload");
    logging::Write(logging::Level::debug,"visible-debug");
    logging::SetLevel(logging::Level::trace);
    // The actual logger charges its complete UTF-8 envelope against the budget.
    diagnostics::budget.state->totals=static_cast<LONG64>((static_cast<uint64_t>(49999)<<32)|4999900);
    diagnostics::budget.state->stopped=0;diagnostics::budget.reported=false;
    logging::Write(logging::Level::trace,"汉字-final-trace");
    logging::Write(logging::Level::trace,"after-budget-must-disappear");
    logging::Write(logging::Level::error,"original-functional-error");
    const auto file=logging::File();logging::Shutdown();
    const auto text=Read(file)+Read(file.parent_path()/(file.stem().native()+L".trace.jsonl"));
    Check(text.find("hidden-debug")==std::string::npos&&text.find("hidden-trace")==std::string::npos,"Filtered levels were written");
    Check(text.find("normal-info")!=std::string::npos&&text.find("visible-debug")!=std::string::npos,"Info/Debug missing");
    Check(text.find("汉字-final-trace")!=std::string::npos&&text.find("after-budget-must-disappear")==std::string::npos,"Managed Trace did not stop");
    Check(text.find("trace_stopped")!=std::string::npos&&text.find("original-functional-error")!=std::string::npos,"Budget hid notice or error");
    Check(text.starts_with("{\"utc\":")&&text.ends_with("}\n"),"Managed JSONL encoding/record boundary changed");
    {std::ofstream config(root/L"Twinmeleon.Logging.ini",std::ios::binary|std::ios::trunc);config<<"level=info\n";}
    // Repeated components represent starts/generations; only managed files may
    // be pruned. This exceeds the directory allowance with complete records.
    const auto evidence=root/L"user-evidence.jsonl";
    {std::ofstream output(evidence,std::ios::binary);output<<"preserve-user-evidence\n";}
    for(unsigned run=0;run<14;++run) {
        Check(logging::Configure(root,"rotation-"+std::to_string(run)),"Rotation configure failed");
        for(unsigned record=0;record<200;++record)logging::Write(logging::Level::info,std::string(8000,'x'));
        logging::Shutdown();
    }
    uint64_t total=0;
    for(const auto& item:std::filesystem::directory_iterator(root))if(item.path().filename().native().starts_with(L"twmn-")&&item.path().extension()==L".jsonl") {
        Check(item.file_size()<=logging::file_bytes,"Rotated file exceeds 1MB");total+=item.file_size();
        const auto row=Read(item.path());Check(row.ends_with("}\n"),"Rotation left a partial record");
    }
    Check(total<=logging::directory_bytes,"Managed directory exceeds 20MB");
    Check(Read(evidence)=="preserve-user-evidence\n","Retention deleted user evidence");
    Check(logging::Configure(root,"pressure",0,nullptr,8),"Pressure configure failed");
    const auto start=std::chrono::steady_clock::now();
    std::vector<std::thread> writers;
    for(unsigned i=0;i<8;++i)writers.emplace_back([]{for(unsigned j=0;j<2000;++j)twinmeleon::logging::Write(twinmeleon::logging::Level::info,std::string(4000,'p'));});
    for(auto& writer:writers)writer.join();
    const auto elapsed=std::chrono::steady_clock::now()-start;
    const auto dropped=logging::Dropped();const auto pressure=logging::File();logging::Shutdown();
    Check(dropped>0,"Pressure did not exercise bounded queue overflow");
    Check(elapsed<std::chrono::seconds(15),"Queue pressure blocked render-style callers");
    Check(Read(pressure).find("log_records_dropped")!=std::string::npos,"Queue overflow was invisible");
    // Large complete records exercise unused file tails: the byte cap must
    // stop further tracing without evicting its earliest accepted evidence.
    ResetLocal();
    const auto retention=root/L"trace-retention";
    Check(logging::Configure(retention,"retention"),"Trace retention configure failed");
    logging::SetLevel(logging::Level::trace);
    for(unsigned i=0;i<14;++i)logging::Write(logging::Level::trace,"retention-"+std::to_string(i)+"-"+std::string(750000,'r'));
    logging::Write(logging::Level::error,"retention-error-remains-visible");
    logging::Shutdown();
    unsigned retained=0;bool first_retained=false,stopped_retained=false,error_retained=false;uint64_t trace_bytes=0;
    for(const auto& item:std::filesystem::directory_iterator(retention))if(item.path().extension()==L".jsonl") {
        const auto rows=Read(item.path());
        first_retained|=rows.find("retention-0-")!=std::string::npos;
        stopped_retained|=rows.find("trace_stopped")!=std::string::npos;
        error_retained|=rows.find("retention-error-remains-visible")!=std::string::npos;
        if(item.path().filename().native().find(L".trace")!=std::wstring::npos){++retained;trace_bytes+=item.file_size();}
        Check(item.file_size()<=logging::file_bytes,"Trace rotation split a record or exceeded its file limit");
    }
    Check(retained==13 && first_retained && stopped_retained && error_retained,"Capped trace lost accepted evidence or failure records");
    Check(trace_bytes<=10000000,"Trace retention expanded the byte budget");
    // Logging failure must be returned/reported without throwing into callers.
    const auto blocked=root/L"blocked";{std::ofstream output(blocked,std::ios::binary);output<<"file";}
    Check(!logging::Configure(blocked,"failure"),"Unwritable log directory was accepted");
    logging::Write(logging::Level::error,"still-no-exception");
    Check(std::filesystem::is_regular_file(blocked),"Logging error changed the unrelated file");
    // root is a freshly-created test-owned directory, never a caller path.
    logging::Shutdown();std::filesystem::remove_all(root);
}
int wmain(int argc,wchar_t** argv) {
    try {
        if(argc>=3 && wcscmp(argv[1],L"--child")==0) {
            diagnostics::detailed=true;
            const auto source=static_cast<DWORD>(std::stoul(argv[2]));
            Check(diagnostics::JoinBudget(source)==0,"Child budget join failed");
            if(argc==4 && wcscmp(argv[3],L"--stopped")==0) {
                Check(!diagnostics::Detailed() && Records()==50000,"New host reset exhausted budget"); return 0;
            }
            const auto event_name=L"Local\\Twinmeleon.TraceTest.Start."+std::to_wstring(source);
            const auto gate=OpenEventW(SYNCHRONIZE,FALSE,event_name.c_str());
            Check(gate && WaitForSingleObject(gate,10000)==WAIT_OBJECT_0,"Trace child start gate failed"); CloseHandle(gate);
            while(diagnostics::ReserveTrace(100)) {}
            Check(Records()==50000 && Bytes()==5000000,"Shared totals differ"); return 0;
        }
        Framework();ResetLocal();
        SetEnvironmentVariableW(L"TWINMELEON_NGX_TRACE_PREFIX",L"source_resource_audit_");
        diagnostics::Initialize();diagnostics::detailed=true;
        Check(diagnostics::ShouldWrite("source_resource_audit_write") && !diagnostics::ShouldWrite("parameter_set")
            && diagnostics::ShouldWrite("observer_error"),"Focused trace must retain selected events and errors");
        diagnostics::trace_event_prefix.clear();SetEnvironmentVariableW(L"TWINMELEON_NGX_TRACE_PREFIX",nullptr);
        std::ostringstream count_output;
        for(unsigned i=0;i<50001;++i) diagnostics::Record(count_output)<<"trace\n";
        Check(!diagnostics::Detailed() && Records()==50000 && Bytes()==300000,"Record cap failed");
        const auto count_text=count_output.str();
        Check(count_text.find("trace_stopped")!=std::string::npos,"Record stop notice missing");
        Check(count_text.find("trace_stopped",count_text.find("trace_stopped")+1)==std::string::npos,"Stop notice repeated");
        diagnostics::Record(count_output,false)<<"{\"event\":\"host_error\",\"detail\":\"original failure\"}\n";
        Check(count_output.str().find("original failure")!=std::string::npos,"Error dropped after cap");

        ResetLocal(); std::ostringstream byte_output;
        std::string utf8_row="汉字"; utf8_row.resize(999,'x');
        for(unsigned i=0;i<10001;++i) diagnostics::Record(byte_output)<<utf8_row<<'\n';
        Check(!diagnostics::Detailed() && Records()==10000 && Bytes()==10000000,"UTF-8 byte cap failed");
        Check(byte_output.str().find("\"reason\":\"byte_limit\"")!=std::string::npos,"Byte stop reason missing");
        ResetLocal(); std::ostringstream oversized_output;
        diagnostics::Record(oversized_output)<<std::string(10000001,'x')<<'\n';
        Check(Records()==0 && Bytes()==0 && oversized_output.str().front()=='{',"Oversized line was partly written");

        ResetLocal(); std::vector<std::thread> threads;
        for(unsigned i=0;i<8;++i) threads.emplace_back([]{ while(diagnostics::ReserveTrace(7)) {} });
        for(auto& thread:threads)thread.join();
        Check(Records()==50000 && Bytes()==350000,"Concurrent cap exceeded");
        diagnostics::detailed=false;
        Check(!diagnostics::ShouldWrite("parameter_set") && diagnostics::ShouldWrite("observer_error"),"Normal logging changed");

        ResetLocal(); Check(diagnostics::JoinBudget(GetCurrentProcessId())==0,"Parent budget join failed");
        const auto event_name=L"Local\\Twinmeleon.TraceTest.Start."+std::to_wstring(GetCurrentProcessId());
        const auto gate=CreateEventW(nullptr,TRUE,FALSE,event_name.c_str()); Check(gate!=nullptr,"Trace start gate failed");
        auto a=Child(GetCurrentProcessId()); auto b=Child(GetCurrentProcessId());
        Sleep(500); Check(SetEvent(gate)!=FALSE,"Trace start gate release failed");
        Finish(a); Finish(b); CloseHandle(gate);
        Check(Records()==50000 && Bytes()==5000000 && !diagnostics::Detailed(),"Source and lanes did not share cap");
        auto replacement=Child(GetCurrentProcessId(),L"--stopped"); Finish(replacement);
        std::cout<<"{\"passed\":true,\"recordCap\":50000,\"byteCap\":10000000,\"utf8Bytes\":true,\"completeLines\":true,\"errorsPreserved\":true,\"concurrentReservations\":true,\"sharedProcesses\":true,\"replacementDoesNotReset\":true,\"runtimeLevels\":true,\"rotation\":true,\"directoryBytes\":20000000,\"queueDropsVisible\":true,\"logFailureDoesNotThrow\":true}\n";
        return 0;
    } catch(const std::exception& error) { std::cerr<<error.what()<<'\n'; return 2; }
}
