#pragma once
#include <Windows.h>
#include <system_error>

namespace ngx_startup_diagnostics {
struct ThreadPriorityApi {
    int Get() const {return GetThreadPriority(GetCurrentThread());}
    bool Set(int value) const {return SetThreadPriority(GetCurrentThread(),value)!=FALSE;}
    DWORD Error() const {return GetLastError();}
};
using PriorityReport=void(*)(const char*,const char*,int,int,DWORD) noexcept;

// Only an initialization call owns this scope. It neither changes the process
// class nor leaves the steady-state render thread at an elevated priority.
template<class Api=ThreadPriorityApi>
class ThreadPriorityScope {
    const char* phase_;
    PriorityReport report_;
    Api api_;
    int previous_=THREAD_PRIORITY_ERROR_RETURN;
    bool changed_=false;
public:
    ThreadPriorityScope(const char* phase,PriorityReport report,Api api={})
        :phase_(phase),report_(report),api_(api) {
        previous_=api_.Get();
        if(previous_==THREAD_PRIORITY_ERROR_RETURN) {
            report_(phase_,"query_failed",previous_,THREAD_PRIORITY_HIGHEST,api_.Error());return;
        }
        if(previous_>=THREAD_PRIORITY_HIGHEST)return;
        if(!api_.Set(THREAD_PRIORITY_HIGHEST)) {
            report_(phase_,"promote_failed",previous_,THREAD_PRIORITY_HIGHEST,api_.Error());return;
        }
        changed_=true;report_(phase_,"promoted",previous_,THREAD_PRIORITY_HIGHEST,0);
    }
    ThreadPriorityScope(const ThreadPriorityScope&)=delete;
    ThreadPriorityScope& operator=(const ThreadPriorityScope&)=delete;
    void Restore() {
        if(!changed_)return;
        if(!api_.Set(previous_)) {
            const auto error=api_.Error();
            changed_=false;
            report_(phase_,"restore_failed",THREAD_PRIORITY_HIGHEST,previous_,error);
            throw std::system_error(static_cast<int>(error),std::system_category(),"Host initialization thread priority restore");
        }
        changed_=false;report_(phase_,"restored",THREAD_PRIORITY_HIGHEST,previous_,0);
    }
    ~ThreadPriorityScope() noexcept {
        if(!changed_)return;
        // Preserve an external initialization exception during unwinding. A
        // failed cleanup remains a separate error with its original Win32 code.
        const bool restored=api_.Set(previous_);
        report_(phase_,restored?"restored":"restore_failed",THREAD_PRIORITY_HIGHEST,previous_,restored?0:api_.Error());
    }
};
}
