#include "startup_thread_priority.hpp"
#include <algorithm>
#include <cassert>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace ngx_startup_diagnostics;
struct Event {std::string operation;DWORD error;};
std::vector<Event> events;
void Report(const char*,const char* operation,int,int,DWORD error) noexcept {events.push_back({operation,error});}
struct Fake {
    int value=THREAD_PRIORITY_NORMAL;
    bool query=true,promote=true,restore=true;
    unsigned sets=0;
    struct Api {
        Fake* f;
        int Get(){return f->query?f->value:THREAD_PRIORITY_ERROR_RETURN;}
        bool Set(int value){++f->sets;if(value==THREAD_PRIORITY_HIGHEST?!f->promote:!f->restore)return false;f->value=value;return true;}
        DWORD Error(){return ERROR_ACCESS_DENIED;}
    };
};
int main() {
    events.reserve(32);
    Fake normal;{ThreadPriorityScope scope("prepare",&Report,Fake::Api{&normal});assert(normal.value==2);scope.Restore();assert(normal.value==0);}
    assert(normal.sets==2 && events.size()==2 && events.back().operation=="restored");
    Fake higher;higher.value=THREAD_PRIORITY_TIME_CRITICAL;{ThreadPriorityScope scope("prepare",&Report,Fake::Api{&higher});}assert(higher.sets==0 && higher.value==15);
    Fake query;query.query=false;{ThreadPriorityScope scope("prepare",&Report,Fake::Api{&query});}assert(query.sets==0 && events.back().operation=="query_failed");
    Fake denied;denied.promote=false;{ThreadPriorityScope scope("prepare",&Report,Fake::Api{&denied});}assert(denied.value==0 && events.back().operation=="promote_failed");
    Fake unwind;
    try {ThreadPriorityScope scope("prepare",&Report,Fake::Api{&unwind});throw std::logic_error("external initializer");}
    catch(const std::logic_error& error){assert(std::string(error.what())=="external initializer");}
    assert(unwind.value==0);
    Fake failed;failed.restore=false;
    try {ThreadPriorityScope scope("prepare",&Report,Fake::Api{&failed});scope.Restore();assert(false);}
    catch(const std::system_error& error){assert(error.code().value()==ERROR_ACCESS_DENIED);}
    assert(events.back().operation=="restore_failed" && events.back().error==ERROR_ACCESS_DENIED);
    const auto before=GetThreadPriority(GetCurrentThread());assert(before!=THREAD_PRIORITY_ERROR_RETURN);
    {ThreadPriorityScope scope("windows",&Report);assert(GetThreadPriority(GetCurrentThread())>=(std::max)(before,THREAD_PRIORITY_HIGHEST));scope.Restore();}
    assert(GetThreadPriority(GetCurrentThread())==before);
    try {ThreadPriorityScope scope("windows_unwind",&Report);throw std::logic_error("original");}
    catch(const std::logic_error&){assert(GetThreadPriority(GetCurrentThread())==before);}
    std::cout<<"startup priority: six API contracts and two Windows scope lifecycles passed\n";
}
