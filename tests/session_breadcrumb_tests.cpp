#include "../src/diagnostics/session_breadcrumb.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

namespace
{
void require(bool condition, const char *message)
{
    if (!condition)
    {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}
} // namespace

void run_session_breadcrumb_tests()
{
    LARGE_INTEGER driver_version = {};
    driver_version.HighPart = MAKELONG(0, 32);
    driver_version.LowPart = MAKELONG(1656, 16);
    require(twinmeleon::format_driver_umd_version(driver_version) == "32.0.16.1656",
        "DXGI driver version fields were formatted incorrectly.");
    const std::wstring module_log = twinmeleon::session_breadcrumb_path(GetModuleHandleW(nullptr));
    require(module_log.ends_with(L"session-breadcrumb.jsonl"),
        "Could not resolve the session log beside the loaded module.");
    wchar_t directory[MAX_PATH] = {};
    require(GetTempPathW(MAX_PATH, directory) != 0, "Could not resolve the temporary directory.");
    wchar_t path[MAX_PATH] = {};
    require(GetTempFileNameW(directory, L"twm", 0, path) != 0, "Could not create a temporary session log.");

    const auto test_root=std::filesystem::path(path).concat(L"-logs");
    const std::wstring log_path=(test_root/L"session-breadcrumb.jsonl").native();
    require(twinmeleon::append_session_breadcrumb(log_path, "Test", "runtime-init"),
        "Could not write the first session breadcrumb.");
    require(twinmeleon::append_session_breadcrumb(log_path, "Test", "ready-generic-d3d12"),
        "Could not append the second session breadcrumb.");
    twinmeleon::session_diagnostics diagnostics;
    diagnostics.configure(log_path, "Test");
    require(diagnostics.audience_config(false) && diagnostics.audience_config(false) &&
        diagnostics.audience_config(true), "Could not record audience configuration transitions.");
    require(diagnostics.sender_initialized(false) && diagnostics.sender_initialized(true),
        "Could not record sender initialization transitions.");
    require(diagnostics.player_surface(1920, 1080) && diagnostics.player_surface(1920, 1080) &&
        diagnostics.player_surface(2560, 1440), "Could not record player resolution changes.");
    require(diagnostics.audience_surface(3840, 1080) && diagnostics.audience_surface(3840, 1080) &&
        diagnostics.sender_initialized(false), "Could not record audience resolution and sender shutdown.");

    const auto managed=twinmeleon::logging::File();
    twinmeleon::logging::Shutdown();
    const HANDLE file = CreateFileW(managed.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    require(file != INVALID_HANDLE_VALUE, "Could not reopen the session log.");
    LARGE_INTEGER length = {};
    require(GetFileSizeEx(file, &length) != 0 && length.QuadPart > 0 && length.QuadPart < 8192,
        "Unexpected session log size.");
    std::string text(static_cast<std::size_t>(length.QuadPart), '\0');
    DWORD read = 0;
    require(ReadFile(file, text.data(), static_cast<DWORD>(text.size()), &read, nullptr) != 0 &&
        read == static_cast<DWORD>(text.size()), "Could not read back the session log.");
    CloseHandle(file);

    require(text.starts_with("{\"utc\":"), "Session log has an unexpected BOM or prefix.");
    require(text.find("\"log_pid\":" + std::to_string(GetCurrentProcessId())) != std::string::npos,
        "Session log omitted the process ID.");
    require(text.find("host_exe=") != std::string::npos &&
        text.find("Twinmeleon.UnitTests.exe") != std::string::npos,
        "Session log omitted the host executable.");
    require(text.find("stage=runtime-init") != std::string::npos &&
        text.find("stage=ready-generic-d3d12") != std::string::npos,
        "Session log did not preserve both lifecycle transitions.");
    require(text.find("\n") != std::string::npos &&
        text.find("\n", text.find("\n") + 1) != std::string::npos,
        "Session log did not append two complete records.");
    const auto count = [&text](std::string_view token) {
        std::size_t result = 0;
        for (std::size_t at = text.find(token); at != std::string::npos;
             at = text.find(token, at + token.size()))
            ++result;
        return result;
    };
    require(count("stage=audience-config") == 2 && count("stage=audience-sender") == 3,
        "Audience state changes were missing or logged twice.");
    require(count("stage=player-surface") == 2 && count("stage=audience-surface") == 2,
        "Surface dimensions were missing or logged on unchanged frames.");
    require(text.find("size=1920x1080") != std::string::npos &&
        text.find("size=2560x1440") != std::string::npos &&
        text.find("size=3840x1080") != std::string::npos &&
        text.find("size=none") != std::string::npos,
        "Session log omitted a real surface transition.");
    require(DeleteFileW(path) != 0, "Could not remove the temporary session log.");
    std::filesystem::remove_all(test_root);
}
