#pragma once

#include <Windows.h>

#include <string>
#include <filesystem>

namespace twinmeleon
{
// The Save dialog owns overwrite consent. Stage the complete UTF-8 bytes beside
// the destination, then publish them, so a failed write cannot truncate it.
inline std::string write_confirmed_preset_to(const std::wstring &path,
    const std::string &program,std::wstring &saved_path,bool overwrite=false)
{
    const std::filesystem::path destination(path);
    if(!destination.has_filename() || _wcsicmp(destination.extension().c_str(),L".twab")!=0)
        return "The preset destination must use the .twab extension.";
    const auto staging=path+L".twmn-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L".tmp";
    const HANDLE file=CreateFileW(staging.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE)return "Could not stage the preset (Win32 "+std::to_string(GetLastError())+").";
    DWORD written=0;
    const bool ok=program.size()<=MAXDWORD && WriteFile(file,program.data(),static_cast<DWORD>(program.size()),&written,nullptr) && written==program.size() && FlushFileBuffers(file);
    const DWORD failure=ok?ERROR_SUCCESS:(written!=program.size()?ERROR_WRITE_FAULT:GetLastError());
    CloseHandle(file);
    const auto discard=[&]{return DeleteFileW(staging.c_str())?std::string{}:" Staging cleanup failed (Win32 "+std::to_string(GetLastError())+").";};
    if(!ok)return "Preset write failed (Win32 "+std::to_string(failure)+")."+discard();
    if(!MoveFileExW(staging.c_str(),path.c_str(),MOVEFILE_WRITE_THROUGH|(overwrite?MOVEFILE_REPLACE_EXISTING:0))) {
        const auto error=GetLastError();
        return "Could not publish the preset (Win32 "+std::to_string(error)+"). Existing files were preserved."+discard();
    }
    saved_path=path;return {};
}
// Retained command-line/test callers still use the shared no-overwrite writer.
inline std::string write_confirmed_preset(const std::wstring &output_directory,
    const std::string &filename_utf8, const std::string &program,
    std::wstring &saved_path)
{
    if (filename_utf8.empty() || filename_utf8.size() > 160 ||
        filename_utf8 == "." || filename_utf8 == ".." ||
        filename_utf8.back() == ' ' || filename_utf8.back() == '.' ||
        filename_utf8.find_first_of("\\/:*?\"<>|") != std::string::npos)
        return "Enter a valid file name without path separators or reserved characters.";
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
        filename_utf8.c_str(), -1, nullptr, 0);
    if (length <= 1)
        return "File name is not valid UTF-8.";
    std::wstring name(static_cast<std::size_t>(length), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, filename_utf8.c_str(), -1,
            name.data(), length) != length)
        return "Could not decode the file name.";
    name.pop_back();
    std::wstring upper = name;
    for (auto &character : upper)
        if (character >= L'a' && character <= L'z') character -= L'a' - L'A';
    const std::wstring stem = upper.substr(0, upper.find(L'.'));
    if (stem == L"CON" || stem == L"PRN" || stem == L"AUX" || stem == L"NUL" ||
        (stem.size() == 4 && ((stem.starts_with(L"COM") || stem.starts_with(L"LPT")) &&
            stem[3] >= L'1' && stem[3] <= L'9')))
        return "This file name is reserved by Windows.";
    const std::wstring extension = L".twab";
    if (name.size() < extension.size() || name.substr(name.size() - extension.size()) != extension)
        name += extension;
    const std::wstring directory = output_directory + L"Presets\\";
    if (!CreateDirectoryW(directory.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
        return "Could not create the Presets directory (Win32 " +
            std::to_string(GetLastError()) + ").";
    return write_confirmed_preset_to(directory+name,program,saved_path);
}
} // namespace twinmeleon
