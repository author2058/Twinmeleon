#include "managed_process_stop.hpp"
#include <cassert>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace ngx_managed;
struct Fake {
    std::vector<DWORD> waits;
    DWORD error=5,code=0;
    bool terminate=true,query=true;
    unsigned cursor=0,terminations=0,queries=0,pauses=0;
    DWORD last_wait_budget=0;
    struct Api {
        Fake* f;
        void Pause(){++f->pauses;}
        DWORD Wait(HANDLE,DWORD budget){f->last_wait_budget=budget;assert(f->cursor<f->waits.size());return f->waits[f->cursor++];}
        bool Terminate(HANDLE){++f->terminations;return f->terminate;}
        bool ExitCode(HANDLE,DWORD& code){++f->queries;code=f->code;return f->query;}
        DWORD Error(){return f->error;}
    };
    ProcessStopResult Run(){return StopProcess(nullptr,Api{this});}
};
void Contracts() {
    Fake normal{{WAIT_OBJECT_0}};auto r=normal.Run();assert(!r.failure && !r.forced && r.exit_code==0 && normal.terminations==0);
    Fake late{{WAIT_TIMEOUT,WAIT_OBJECT_0}};r=late.Run();assert(!r.failure && !r.forced && r.initial_wait==WAIT_TIMEOUT && late.terminations==0);
    Fake race{{WAIT_TIMEOUT,WAIT_TIMEOUT,WAIT_OBJECT_0},5,0,false};r=race.Run();assert(!r.failure && !r.forced && r.termination_attempted && r.termination_error==5);
    Fake killed{{WAIT_TIMEOUT,WAIT_TIMEOUT,WAIT_OBJECT_0},0,2,true};r=killed.Run();assert(!r.failure && r.forced && r.exit_code==2 && killed.last_wait_budget==INFINITE);
    Fake forced_zero{{WAIT_TIMEOUT,WAIT_TIMEOUT,WAIT_OBJECT_0},0,0,true};r=forced_zero.Run();assert(!r.failure && r.forced && r.exit_code==0 && forced_zero.terminations==1);
    Fake denied{{WAIT_TIMEOUT,WAIT_TIMEOUT,WAIT_TIMEOUT},5,0,false};r=denied.Run();assert(r.failure && r.error==5 && denied.queries==0 && denied.last_wait_budget==0);
    Fake unknown{{WAIT_TIMEOUT,WAIT_TIMEOUT,WAIT_OBJECT_0},87,0,false};r=unknown.Run();assert(r.failure && r.error==87); // never hide an unrelated API failure
    Fake pending{{WAIT_TIMEOUT,WAIT_TIMEOUT,WAIT_TIMEOUT},0,2,true};r=pending.Run();assert(r.failure && r.forced && pending.queries==0);
    Fake wait_failure{{WAIT_FAILED},6};r=wait_failure.Run();assert(r.failure && r.error==6 && wait_failure.terminations==0);
    Fake recheck_failure{{WAIT_TIMEOUT,WAIT_FAILED},6};r=recheck_failure.Run();assert(r.failure && r.error==6 && recheck_failure.terminations==0);
    Fake final_failure{{WAIT_TIMEOUT,WAIT_TIMEOUT,WAIT_FAILED},6};r=final_failure.Run();assert(r.failure && r.error==6);
    Fake query_failure{{WAIT_OBJECT_0},6,0,true,false};r=query_failure.Run();assert(r.failure && r.error==6);
    Fake code259{{WAIT_OBJECT_0},0,STILL_ACTIVE};r=code259.Run();assert(!r.failure && r.exit_code==259); // signaled, not an active process
    struct Unexpected : Fake::Api {DWORD Wait(HANDLE,DWORD){throw std::logic_error("original failure");}};
    try {StopProcess(nullptr,Unexpected{{&normal}});assert(false);}catch(const std::logic_error& e){assert(std::string(e.what())=="original failure");}
}
void RealChild(const wchar_t* image,const wchar_t* mode,DWORD expected,bool forced) {
    std::wstring command=L"\""+std::wstring(image)+L"\" "+mode;
    STARTUPINFOW startup{sizeof(startup)};startup.dwFlags=STARTF_USESHOWWINDOW;startup.wShowWindow=SW_HIDE;
    PROCESS_INFORMATION process{};Sleep(500);
    if(!CreateProcessW(image,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process))throw std::runtime_error("Test child creation failed");
    CloseHandle(process.hThread);
    const auto result=StopProcess(process.hProcess);
    assert(!result.failure && result.final_wait==WAIT_OBJECT_0 && result.exit_code==expected && result.forced==forced);
    CloseHandle(process.hProcess);
}
int wmain(int argc,wchar_t** argv) {
    if(argc==2){if(wcscmp(argv[1],L"hang")==0)Sleep(INFINITE);return wcscmp(argv[1],L"259")==0?259:0;}
    Contracts();
    RealChild(argv[0],L"0",0,false);RealChild(argv[0],L"259",259,false);RealChild(argv[0],L"hang",2,true);
    std::cout<<"managed process stop: 14 deterministic contracts and 3 Windows child lifecycles passed\n";
}
