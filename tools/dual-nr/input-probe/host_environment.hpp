#pragma once
#include <tlhelp32.h>
#include <vector>
#include <string_view>
#include <string>
#include <stdexcept>
#include <iomanip>
#include <iostream>

namespace input_probe {
inline std::string Utf8(std::wstring_view value) {
    if (value.empty()) return {};
    const auto length = static_cast<int>(value.size());
    const auto bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), length, nullptr, 0, nullptr, nullptr);
    if (!bytes) throw std::runtime_error("UTF-16 environment/path conversion failed");
    std::string result(bytes, '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), length, result.data(), bytes, nullptr, nullptr) != bytes)
        throw std::runtime_error("UTF-8 environment/path conversion failed");
    return result;
}
inline std::string EnvironmentText(const wchar_t* name, const char* fallback) {
    const auto size = GetEnvironmentVariableW(name, nullptr, 0);
    if (!size) return fallback;
    std::vector<wchar_t> text(size);
    SetLastError(ERROR_SUCCESS);
    const auto length = GetEnvironmentVariableW(name, text.data(), size);
    if ((!length && GetLastError() != ERROR_SUCCESS) || length >= size)
        throw std::runtime_error("Environment text changed during read");
    return Utf8({text.data(), length});
}
// Diagnostic identity after the first completed evaluation; no private plugin state.
inline void ReportHostEnvironment(const char* phase="first_completed_evaluation") {
    Sleep(500);
    wchar_t path[32768]{};
    auto length = GetModuleFileNameW(nullptr, path, 32768);
    if (!length || length >= 32768) throw std::runtime_error("Host executable path read failed");
    const auto executable = Utf8({path, length});
    length = GetCurrentDirectoryW(32768, path);
    if (!length || length >= 32768) throw std::runtime_error("Host working directory read failed");
    const auto directory = Utf8({path, length});
    const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snapshot == INVALID_HANDLE_VALUE) throw std::runtime_error("Host module snapshot failed");
    MODULEENTRY32W module{}; module.dwSize = sizeof(module);
    std::vector<std::string> modules;
    struct Range { uintptr_t base; unsigned bytes; };
    std::vector<Range> ranges;
    bool found = Module32FirstW(snapshot, &module) != FALSE;
    while (found) {
        modules.push_back(Utf8(module.szExePath));
        ranges.push_back({reinterpret_cast<uintptr_t>(module.modBaseAddr),module.modBaseSize});
        found = Module32NextW(snapshot, &module) != FALSE;
    }
    const auto error = GetLastError();
    CloseHandle(snapshot);
    if (error != ERROR_NO_MORE_FILES) throw std::runtime_error("Host module enumeration failed: " + std::to_string(error));
    std::cout << "{\"hostEnvironment\":true,\"phase\":"<<std::quoted(phase)<<",\"exe\":" << std::quoted(executable)
        << ",\"workingDirectory\":" << std::quoted(directory) << ",\"modules\":[";
    for (size_t i = 0; i < modules.size(); ++i) { if (i) std::cout << ','; std::cout << std::quoted(modules[i]); }
    std::cout << "],\"moduleRanges\":[";
    for (size_t i = 0; i < modules.size(); ++i) {
        if(i)std::cout<<',';
        std::cout<<"{\"path\":"<<std::quoted(modules[i])<<",\"base\":"<<ranges[i].base<<",\"bytes\":"<<ranges[i].bytes<<"}";
    }
    std::cout << "]}" << std::endl;
}
}
