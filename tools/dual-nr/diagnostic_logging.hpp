#pragma once
#include <windows.h>
#include <algorithm>
#include <iterator>
#include <atomic>
#include <cstdint>
#include <sstream>
#include <string_view>
#include <syncstream>
#include "../../src/diagnostics/logging.hpp"

namespace twmn_diagnostics {
// Full call tracing is an explicit experiment. Ordinary sessions keep lifecycle,
// contract changes and failures without serializing the real-time call stream.
inline bool detailed = false;
inline bool trace_available = true;
inline std::string trace_event_prefix;
inline bool ReserveTrace(size_t bytes);
inline std::string StopFields();
inline constexpr unsigned record_limit = 50000;
inline constexpr unsigned byte_limit = 10000000; // Decimal MB, including UTF-8 bytes and newline.
struct alignas(8) TraceState {
    volatile LONG64 totals = 0; // High 32 bits: records; low 32 bits: bytes.
    volatile LONG stopped = 0; // 1: records, 2: bytes.
};
struct TraceBudget {
    TraceState local;
    TraceState* state = &local;
    HANDLE mapping = nullptr;
    std::atomic<bool> reported = false;
    ~TraceBudget() {
        if(mapping) { UnmapViewOfFile(state); CloseHandle(mapping); }
    }
};
inline TraceBudget budget;
// Join the source game's budget, including replacement generations of its hosts.
// A source creation time prevents a surviving old host from sharing a reused PID.
inline DWORD JoinBudget(DWORD source_pid) {
    const bool self = source_pid == GetCurrentProcessId();
    const auto process = self ? GetCurrentProcess() : OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, source_pid);
    if(!process) { detailed=false; trace_available=false; return GetLastError(); }
    FILETIME created{}, exited{}, kernel{}, user{};
    const auto found = GetProcessTimes(process, &created, &exited, &kernel, &user);
    const auto error = found ? ERROR_SUCCESS : GetLastError();
    if(!self) CloseHandle(process);
    if(error) { detailed=false; trace_available=false; return error; }
    const auto identity = (static_cast<uint64_t>(created.dwHighDateTime)<<32) | created.dwLowDateTime;
    const auto name = L"Local\\Twinmeleon.TraceBudget.v1."+std::to_wstring(source_pid)+L"."+std::to_wstring(identity);
    const auto mapping = CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(TraceState),name.c_str());
    if(!mapping) { detailed=false; trace_available=false; return GetLastError(); }
    const auto state = static_cast<TraceState*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(TraceState)));
    if(!state) { const auto failure=GetLastError(); CloseHandle(mapping); detailed=false; trace_available=false; return failure; }
    if(budget.mapping) { UnmapViewOfFile(budget.state); CloseHandle(budget.mapping); }
    budget.mapping=mapping; budget.state=state; budget.reported=false;
    trace_available=true;
    return ERROR_SUCCESS;
}
inline void Initialize() {
    twinmeleon::logging::SetTraceGate(&ReserveTrace,&StopFields);
    wchar_t trace[2]{};
    detailed = (GetEnvironmentVariableW(L"TWINMELEON_NGX_TRACE", trace, 2) == 1 && trace[0] == L'1')
        || GetEnvironmentVariableW(L"TWINMELEON_NGX_PROBE_LOG", nullptr, 0) > 1;
    const auto length=GetEnvironmentVariableW(L"TWINMELEON_NGX_TRACE_PREFIX",nullptr,0);
    if(length) {
        std::wstring value(length,L'\0');const auto used=GetEnvironmentVariableW(L"TWINMELEON_NGX_TRACE_PREFIX",value.data(),length);
        if(used && used<length) {
            const auto bytes=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,value.data(),used,nullptr,0,nullptr,nullptr);
            trace_event_prefix.resize(bytes);
            if(bytes)WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,value.data(),used,trace_event_prefix.data(),bytes,nullptr,nullptr);
        }
    }
}
inline bool Detailed() { return trace_available && (twinmeleon::logging::Configured()?twinmeleon::logging::Enabled(twinmeleon::logging::Level::trace):detailed) && !InterlockedCompareExchange(&budget.state->stopped,0,0); }
inline bool ReserveTrace(size_t bytes) {
    if(!Detailed()) return false;
    auto previous=InterlockedCompareExchange64(&budget.state->totals,0,0);
    for(;;) {
        const auto records=static_cast<unsigned>(static_cast<uint64_t>(previous)>>32);
        const auto used=static_cast<unsigned>(previous);
        if(records>=record_limit || bytes>byte_limit-used) {
            InterlockedCompareExchange(&budget.state->stopped,records>=record_limit?1:2,0);
            return false;
        }
        if(!Detailed()) return false;
        const auto next=(static_cast<uint64_t>(records+1)<<32) | (used+bytes);
        const auto actual=InterlockedCompareExchange64(&budget.state->totals,static_cast<LONG64>(next),previous);
        if(actual==previous) {
            if(records+1==record_limit || used+bytes==byte_limit)
                InterlockedCompareExchange(&budget.state->stopped,records+1==record_limit?1:2,0);
            return true;
        }
        previous=actual;
    }
}
inline std::string StopFields() {
    if(!trace_available) return {};
    const auto reason=InterlockedCompareExchange(&budget.state->stopped,0,0);
    if(!reason || budget.reported.exchange(true)) return {};
    const auto totals=static_cast<uint64_t>(InterlockedCompareExchange64(&budget.state->totals,0,0));
    return ",\"reason\":\""+std::string(reason==1?"record_limit":"byte_limit")+"\",\"records\":"+std::to_string(totals>>32)
        +",\"bytes\":"+std::to_string(static_cast<unsigned>(totals))+",\"record_limit\":"+std::to_string(record_limit)
        +",\"byte_limit\":"+std::to_string(byte_limit)+",\"scope\":\"game_session\",\"detailed_trace\":false";
}
inline void ReportStop(std::ostream& output) {
    if(const auto fields=StopFields(); !fields.empty())
        std::osyncstream(output)<<"{\"event\":\"trace_stopped\",\"tick_ms\":"<<GetTickCount64()<<fields<<"}\n"<<std::flush;
}
// Buffer a complete record so the cap never leaves half a JSON/text line.
// Ordinary records and errors bypass the detailed budget.
class Record {
    std::ostream& output_;
    bool trace_;
    bool enabled_;
    twinmeleon::logging::Level level_;
    std::ostringstream row_;
public:
    explicit Record(std::ostream& output,bool trace=true,twinmeleon::logging::Level level=twinmeleon::logging::Level::off):output_(output),trace_(trace),enabled_(!trace||Detailed()),level_(level) {}
    ~Record() {
        if(!enabled_) return;
        const auto row=row_.str();
        auto level=trace_?twinmeleon::logging::Level::trace:twinmeleon::logging::MessageLevel(row);
        if(!trace_ && level_!=twinmeleon::logging::Level::off)level=level_;
        if(!trace_ && level==twinmeleon::logging::Level::trace)level=twinmeleon::logging::Level::info;
        if(twinmeleon::logging::WriteStream(output_,row,level))return;
        if(!trace_ || ReserveTrace(row.size())) std::osyncstream(output_)<<row<<std::flush;
        ReportStop(output_);
    }
    template<class T> Record& operator<<(const T& value) { if(enabled_)row_<<value; return *this; }
    Record& operator<<(std::ostream& (*operation)(std::ostream&)) { if(enabled_)operation(row_); return *this; }
};
inline bool IsTraceEvent(std::string_view event) { return twinmeleon::logging::EventLevel(event)==twinmeleon::logging::Level::trace; }
inline bool SelectedTraceEvent(std::string_view event) { return trace_event_prefix.empty() || event.starts_with(trace_event_prefix); }
inline bool ShouldWrite(std::string_view event) {
    if(IsTraceEvent(event))return Detailed() && SelectedTraceEvent(event);
    return twinmeleon::logging::Enabled(twinmeleon::logging::EventLevel(event));
}
}
