#pragma once
#include <Windows.h>
#include "../diagnostics/logging.hpp"
#include <atomic>
#include <cstdint>
#include <sstream>
#include <type_traits>

namespace twinmeleon::cursor_focus_diagnostics
{
inline bool enabled()
{
    static const bool value = GetEnvironmentVariableW(L"TWINMELEON_CURSOR_TRACE", nullptr, 0) != 0;
    return value;
}

struct snapshot
{
    HWND capture = nullptr;
    HWND foreground = nullptr;
    CURSORINFO cursor{sizeof(CURSORINFO)};
    bool valid = false;
    explicit snapshot(bool query = true)
    {
        if (!query) return;
        capture = GetCapture(); foreground = GetForegroundWindow(); valid = GetCursorInfo(&cursor) != FALSE;
    }
    bool operator==(const snapshot &other) const
    {
        return capture == other.capture && foreground == other.foreground && valid == other.valid &&
            cursor.flags == other.cursor.flags && cursor.hCursor == other.cursor.hCursor;
    }
};

inline void append(std::ostream &out, const snapshot &value)
{
    out << "capture=" << reinterpret_cast<std::uintptr_t>(value.capture)
        << ",foreground=" << reinterpret_cast<std::uintptr_t>(value.foreground)
        << ",valid=" << value.valid << ",flags=" << value.cursor.flags
        << ",image=" << reinterpret_cast<std::uintptr_t>(value.cursor.hCursor);
}

inline std::atomic<std::uint64_t> trace_budget{0};
inline std::atomic<bool> trace_stopped{false};
inline std::atomic<unsigned> sequence{0};
inline thread_local UINT current_message = 0;
inline thread_local bool current_queued = false;

inline void record(const std::string &message)
{
    // Same user-selected ceilings as the existing detailed call trace. This
    // explicit input experiment does not enable the full graphics call trace.
    auto previous = trace_budget.load(std::memory_order_relaxed);
    for (;;)
    {
        const auto records = previous >> 32;
        const auto bytes = static_cast<unsigned>(previous);
        if (records >= 50000 || message.size() > 10000000 - bytes)
        {
            if (!trace_stopped.exchange(true))
                logging::Write(logging::Level::warn, "Cursor focus trace stopped: 50000 records or 10000000 bytes");
            return;
        }
        const auto next = ((records + 1) << 32) | (bytes + message.size());
        if (trace_budget.compare_exchange_weak(previous, next, std::memory_order_relaxed)) break;
    }
    logging::Write(logging::Level::info, "cursor_focus seq=" + std::to_string(sequence.fetch_add(1)) +
        " tick=" + std::to_string(GetTickCount64()) + " tid=" + std::to_string(GetCurrentThreadId()) + " " + message);
}

inline void stack(std::ostream &out)
{
    void *frames[12]{};
    const auto count = CaptureStackBackTrace(2, 12, frames, nullptr);
    for (USHORT i = 0; i < count; ++i)
    {
        HMODULE module = nullptr;
        wchar_t path[MAX_PATH]{};
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(frames[i]), &module) && GetModuleFileNameW(module, path, MAX_PATH))
        {
            const wchar_t *name = wcsrchr(path, L'\\');
            name = name ? name + 1 : path;
            char utf8[MAX_PATH * 3]{};
            WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name, -1, utf8, sizeof(utf8), nullptr, nullptr);
            out << utf8 << "+0x" << std::hex <<
                (reinterpret_cast<std::uintptr_t>(frames[i]) - reinterpret_cast<std::uintptr_t>(module)) << std::dec;
        }
        else out << "0x" << std::hex << reinterpret_cast<std::uintptr_t>(frames[i]) << std::dec;
        if (i + 1 < count) out << ';';
    }
}

inline void api(const char *name, const snapshot &before, const snapshot &after, std::intptr_t argument, std::intptr_t result)
{
    if (before == after && std::string_view(name) == "SetCursor") return;
    std::ostringstream row;
    row << "api=" << name << " argument=" << argument << " result=" << result
        << " message=" << current_message << " queued=" << current_queued << " before[";
    append(row, before);
    row << "] after["; append(row, after); row << "] stack="; stack(row);
    record(row.str());
}
template<class Call> auto observe(const char* name,std::intptr_t argument,Call call) {
    if(!enabled())return call();
    const DWORD entry_error=GetLastError();const snapshot before;SetLastError(entry_error);
    const auto result=call();const DWORD result_error=GetLastError();const snapshot after;
    if constexpr(std::is_pointer_v<decltype(result)>)api(name,before,after,argument,reinterpret_cast<std::intptr_t>(result));
    else api(name,before,after,argument,static_cast<std::intptr_t>(result));
    SetLastError(result_error);return result;
}

struct message_scope
{
    DWORD saved_error = GetLastError();
    bool active = enabled();
    bool selected = false;
    UINT previous = current_message;
    bool previous_queued = current_queued;
    UINT message;
    bool queued;
    const char *route = "entry";
    snapshot before{false};

    message_scope(HWND window, UINT value, WPARAM wparam, LPARAM lparam, bool from_queue) : message(value), queued(from_queue)
    {
        if (!active) { SetLastError(saved_error); return; }
        current_message = value; current_queued = from_queue;
        selected = value == WM_MOUSEACTIVATE || value == WM_ACTIVATE || value == WM_ACTIVATEAPP ||
            value == WM_SETFOCUS || value == WM_KILLFOCUS || value == WM_CAPTURECHANGED ||
            value == WM_LBUTTONDOWN || value == WM_LBUTTONUP || value == WM_CANCELMODE;
        if (!selected) { SetLastError(saved_error); return; }
        before = snapshot{};
        std::ostringstream row;
        row << "phase=enter message=" << value << " queued=" << queued << " hwnd=" <<
            reinterpret_cast<std::uintptr_t>(window) << " wparam=" << wparam << " lparam=" << lparam << " state[";
        append(row, before); row << ']'; record(row.str());
        SetLastError(saved_error);
    }
    ~message_scope()
    {
        if (!active) return;
        const DWORD exit_error = GetLastError();
        if (selected)
        {
            std::ostringstream row;
            row << "phase=leave message=" << message << " queued=" << queued << " route=" << route << " state[";
            append(row, snapshot{}); row << ']'; record(row.str());
        }
        current_message = previous; current_queued = previous_queued;
        SetLastError(exit_error);
    }
};

bool install(std::string &error);
}
