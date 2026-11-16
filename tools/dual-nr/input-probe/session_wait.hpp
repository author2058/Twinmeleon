#pragma once
#include "shared_input.hpp"

namespace input_probe {
// Explicit normal shutdown is distinct from an unexpected process death or diagnostic timeout.
struct SourceClosing {};
class HostSession {
    HANDLE process_ = nullptr, closing_ = nullptr, failed_ = nullptr;
    unsigned pid_;
public:
    SharedInput* source = nullptr;
    explicit HostSession(unsigned pid) : pid_(pid) {
        Sleep(500);
        process_ = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!process_) throw std::runtime_error("Source process Open failed: " + std::to_string(GetLastError()));
        closing_ = OpenEventW(SYNCHRONIZE, FALSE, Name(pid, L"source-closing").c_str());
        failed_ = OpenEventW(SYNCHRONIZE | EVENT_MODIFY_STATE, FALSE, Name(pid, L"session-failed").c_str());
        if (!closing_ || !failed_) {
            const auto error = GetLastError();
            if (closing_) CloseHandle(closing_);
            if (failed_) CloseHandle(failed_);
            CloseHandle(process_);
            throw std::runtime_error("Session events Open failed: " + std::to_string(error));
        }
    }
    ~HostSession() { if (failed_) CloseHandle(failed_); if (closing_) CloseHandle(closing_); if (process_) CloseHandle(process_); }
    DWORD Wait(const HANDLE* requested, unsigned count, DWORD budget, const char* operation) {
        if (!count || count > 2) throw std::runtime_error("Invalid session wait event count");
        HANDLE events[5] = {failed_, closing_, process_};
        for (unsigned i = 0; i < count; ++i) events[3+i] = requested[i];
        const auto result = WaitForMultipleObjects(3+count, events, FALSE, budget);
        if (result == WAIT_OBJECT_0) throw std::runtime_error(std::string("Session failed: ") + (source ? source->error : "before metadata opened"));
        if (result == WAIT_OBJECT_0+1) throw SourceClosing{};
        if (result == WAIT_OBJECT_0+2) {
            if (WaitForSingleObject(closing_, 0) == WAIT_OBJECT_0) throw SourceClosing{};
            Sleep(500);
            DWORD code;
            if (!GetExitCodeProcess(process_, &code)) throw std::runtime_error("Source exit code query failed: " + std::to_string(GetLastError()));
            throw std::runtime_error("Source process exited unexpectedly: pid=" + std::to_string(pid_) + " exit=" + std::to_string(code));
        }
        if (result >= WAIT_OBJECT_0+3 && result < WAIT_OBJECT_0+3+count) return result-3;
        if (result == WAIT_TIMEOUT) throw std::runtime_error(std::string(operation) + " diagnostic wait budget expired");
        throw std::runtime_error(std::string(operation) + " wait failed: result=" + std::to_string(result) + " win32=" + std::to_string(GetLastError()));
    }
    DWORD Wait(HANDLE requested, DWORD budget, const char* operation) { return Wait(&requested, 1, budget, operation); }
    void PublishFailure(unsigned lane, const char* error) {
        if (source) {
            strncpy_s(source->outputs[lane].error, error, _TRUNCATE);
            if (source->phase != failed) {
                snprintf(source->error, sizeof(source->error), "Host lane %u: %s", lane, error);
                InterlockedExchange(&source->phase, failed);
            }
        }
        SetEvent(failed_);
    }
};
}
