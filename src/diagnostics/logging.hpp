#pragma once
#include <windows.h>
#include <filesystem>
#include <ostream>
#include <streambuf>
#include <string>
#include <string_view>

namespace twinmeleon::logging {
enum class Level : unsigned { trace, debug, info, warn, error, critical, off };
inline constexpr size_t file_bytes = 1000000;
inline constexpr size_t directory_bytes = 20000000;
inline constexpr size_t queue_records = 2048;
using ErrorReporter = void (*)(const char*);
using TraceGate = bool (*)(size_t);
using TraceNotice = std::string (*)();

// All framework code is compiled into its consumer; no logging DLL is loaded.
bool Configure(const std::filesystem::path& directory, std::string_view component,
               DWORD source_pid = 0, ErrorReporter report = nullptr,
               size_t queue_size = queue_records) noexcept;
bool Configured() noexcept;
bool Enabled(Level level) noexcept;
void SetLevel(Level level) noexcept;
Level CurrentLevel() noexcept;
void SetTraceGate(TraceGate gate, TraceNotice notice) noexcept;
void Write(Level level, std::string_view message, bool trace_budget = true) noexcept;
// Rare lifecycle evidence: bypass the asynchronous queue and flush this record
// to the OS/device before returning. Never call from a render loop or DllMain.
bool Checkpoint(Level level, std::string_view message) noexcept;
void Flush() noexcept;
// Call outside DllMain, after the last runtime is retired. Configure can reopen.
void Shutdown() noexcept;
std::filesystem::path Directory();
std::filesystem::path File();
std::filesystem::path DefaultDirectory(HMODULE module);
Level EventLevel(std::string_view event) noexcept;
Level MessageLevel(std::string_view message) noexcept;
std::string_view Name(Level level) noexcept;
bool ParseLevel(std::string_view text, Level& level) noexcept;
size_t Dropped() noexcept;

// Adapts old diagnostic streams without changing their JSON event contracts.
// A whole line is dispatched atomically, and flush never waits for disk IO.
class LineBuffer final : public std::streambuf {
public:
    void Record(std::string_view message, Level level, bool trace_budget = true);
protected:
    std::streamsize xsputn(const char* text, std::streamsize count) override;
    int_type overflow(int_type ch) override;
    int sync() override;
};
class Stream final : public std::ostream {
    LineBuffer buffer_;
public:
    Stream() : std::ostream(&buffer_) {}
};
// Returns false for ordinary test/CLI streams; those retain their old contract.
bool WriteStream(std::ostream& stream, std::string_view message, Level level,
                 bool trace_budget = true);
// The host retires its console owner after runtime writers have stopped, but
// public API hooks can still forward DLL detach calls after CRT teardown.
// Keep formatting inside this boundary: even an empty stream needs its locale.
bool ConsoleAvailable() noexcept;
template<class Writer> void WithConsole(Writer&& writer) {
    if (ConsoleAvailable()) writer();
}
class CaptureConsole final {
    LineBuffer output_, error_;
    std::streambuf* old_output_ = nullptr;
    std::streambuf* old_error_ = nullptr;
public:
    CaptureConsole();
    void Start();
    ~CaptureConsole();
};
}
