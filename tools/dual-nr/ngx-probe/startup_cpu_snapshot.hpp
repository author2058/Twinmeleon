#pragma once
#include <Windows.h>
#include <sstream>

namespace ngx_startup_diagnostics {
inline unsigned long long Time(const FILETIME& value) {
    return (static_cast<unsigned long long>(value.dwHighDateTime)<<32)|value.dwLowDateTime;
}
// Cumulative counters: subtract two checkpoints on the same thread. Process
// CPU includes other host threads and must not be added to this thread's CPU.
inline std::string CpuFields() {
    FILETIME created{},exited{},kernel{},user{};
    std::ostringstream row;
    row<<",\"thread\":"<<GetCurrentThreadId();
    if(GetThreadTimes(GetCurrentThread(),&created,&exited,&kernel,&user))
        row<<",\"thread_kernel_100ns\":"<<Time(kernel)<<",\"thread_user_100ns\":"<<Time(user);
    else row<<",\"thread_times_win32\":"<<GetLastError();
    if(GetProcessTimes(GetCurrentProcess(),&created,&exited,&kernel,&user))
        row<<",\"process_kernel_100ns\":"<<Time(kernel)<<",\"process_user_100ns\":"<<Time(user);
    else row<<",\"process_times_win32\":"<<GetLastError();
    return row.str();
}
}
