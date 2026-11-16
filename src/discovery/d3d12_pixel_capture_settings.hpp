#pragma once
#include <Windows.h>
#include <charconv>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>

namespace twinmeleon::pixel_capture {
struct settings {
    std::filesystem::path directory;
    unsigned long long frames=16;
};
inline std::string_view trim(std::string_view text) {
    const auto begin=text.find_first_not_of(" \t\r");
    if(begin==text.npos)return {};
    return text.substr(begin,text.find_last_not_of(" \t\r")-begin+1);
}
inline std::wstring wide(std::string_view text) {
    if(text.empty())return {};
    const auto count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),nullptr,0);
    if(!count)throw std::runtime_error("Twinmeleon.ini must use valid UTF-8.");
    std::wstring result(static_cast<size_t>(count),L'\0');
    if(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),result.data(),count)!=count)
        throw std::runtime_error("Twinmeleon.ini UTF-8 decoding failed.");
    return result;
}
// Read only on an explicit capture command. Merely storing these parameters
// never enables readback, file polling, or the replay diagnostic catalog.
inline settings read(const std::filesystem::path& file) {
    std::ifstream input(file,std::ios::binary);
    if(!input)throw std::runtime_error("Cannot read Twinmeleon.ini.");
    const std::string contents((std::istreambuf_iterator<char>(input)),{});
    if(input.bad())throw std::runtime_error("Cannot finish reading Twinmeleon.ini.");
    if(contents.starts_with("\xEF\xBB\xBF"))throw std::runtime_error("Twinmeleon.ini must use UTF-8 without a BOM.");
    (void)wide(contents);
    settings result;
    std::string_view remaining=contents;
    bool section=false;
    while(!remaining.empty()) {
        const auto end=remaining.find('\n');
        const auto line=trim(remaining.substr(0,end));
        remaining=end==remaining.npos?std::string_view{}:remaining.substr(end+1);
        if(line.empty() || line.starts_with(';') || line.starts_with('#'))continue;
        if(line.starts_with('[')){section=line=="[TwinmeleonDebug]";continue;}
        if(!section)continue;
        const auto equals=line.find('=');
        if(equals==line.npos)continue;
        const auto key=trim(line.substr(0,equals)),value=trim(line.substr(equals+1));
        if(key=="PixelCaptureDirectory")result.directory=wide(value);
        else if(key=="PixelCaptureFrames") {
            const auto parsed=std::from_chars(value.data(),value.data()+value.size(),result.frames);
            if(parsed.ec!=std::errc{} || parsed.ptr!=value.data()+value.size() || !result.frames)
                throw std::runtime_error("PixelCaptureFrames must be a positive whole number.");
        }
    }
    if(result.directory.empty())throw std::runtime_error("Set PixelCaptureDirectory in [TwinmeleonDebug] in Twinmeleon.ini.");
    if(result.directory.is_relative())result.directory=file.parent_path()/result.directory;
    result.directory=std::filesystem::absolute(result.directory).lexically_normal();
    return result;
}
inline std::string utf8(const std::filesystem::path& value) {
    const auto bytes=value.u8string();return {reinterpret_cast<const char*>(bytes.data()),bytes.size()};
}
inline std::filesystem::path begin(const settings& config) {
    FILETIME time{};GetSystemTimePreciseAsFileTime(&time);
    const auto stamp=(static_cast<unsigned long long>(time.dwHighDateTime)<<32)|time.dwLowDateTime;
    const auto directory=config.directory/(L"capture-"+std::to_wstring(stamp)+L"-"+std::to_wstring(GetCurrentProcessId()));
    std::filesystem::create_directories(config.directory);
    if(!std::filesystem::create_directory(directory))throw std::runtime_error("The pixel capture folder already exists.");
    SYSTEMTIME utc{};FileTimeToSystemTime(&time,&utc);
    char armed[32]{};
    sprintf_s(armed,"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",utc.wYear,utc.wMonth,utc.wDay,utc.wHour,utc.wMinute,utc.wSecond,utc.wMilliseconds);
    std::ofstream marker(directory/L"capture-ready.json",std::ios::binary);
    marker.exceptions(std::ios::failbit|std::ios::badbit);
    marker<<"{\"armedAt\":\""<<armed<<"\",\"trigger\":\"explicit-command\",\"sample_target\":"<<config.frames<<"}\n";
    marker.close();return directory;
}
}
