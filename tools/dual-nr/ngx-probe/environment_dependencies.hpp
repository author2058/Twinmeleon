#pragma once
#include "package_inspection.hpp"
#include <array>
#include <optional>
#include <winver.h>
#pragma comment(lib,"version.lib")

namespace ngx_environment::dependencies {
namespace fs=std::filesystem;
inline constexpr const wchar_t* library_name=L"nvngx_dlss.dll";
inline const std::string& Placeholder() {
    static const std::string text=[] {
        std::string value="Twinmeleon installer compatibility placeholder\n\n"
            "This is a plain-text placeholder, not a Windows DLL.\n"
            "It contains no NVIDIA software, executable code, model, signature or version information.\n"
            "NVIDIA did not create this placeholder.\n\n"
            "The filename nvngx_dlss.dll is used only for compatibility with external installers\n"
            "that identify an installation folder by filenames.\n"
            "This file does not implement DLSS and cannot be loaded as a library.\n\n"
            "Install your chosen plugin into this environment before selecting it in Twinmeleon.\n"
            "Do not copy this placeholder over an existing runtime DLL.\nPadding: ";
        value.append(1023-value.size(),'.');value+='\n';return value;
    }();
    return text;
}
inline bool IsPlaceholder(const fs::path& path) {
    if(!fs::is_regular_file(path) || fs::file_size(path)!=Placeholder().size())return false;
    std::ifstream input(path,std::ios::binary);std::array<char,1024> bytes{};
    if(!input.read(bytes.data(),bytes.size()))throw std::runtime_error("Cannot read installer placeholder: "+input_probe::Utf8(path.native()));
    return std::equal(bytes.begin(),bytes.end(),Placeholder().begin());
}
inline bool RemovePlaceholder(const fs::path& path) {
    // Lock the exact file while checking/removing it. A concurrent installer
    // must not turn a previously checked placeholder into a user DLL we erase.
    const auto file=CreateFileW(path.c_str(),GENERIC_READ|DELETE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE) {
        const auto error=GetLastError();if(error==ERROR_FILE_NOT_FOUND)return false;
        throw std::runtime_error("Open installer placeholder for removal win32="+std::to_string(error));
    }
    LARGE_INTEGER size{};std::array<char,1024> bytes{};DWORD read=0;
    const bool sized=GetFileSizeEx(file,&size)!=FALSE;
    const bool loaded=sized && (size.QuadPart!=static_cast<LONGLONG>(bytes.size()) || ReadFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&read,nullptr)!=FALSE);
    if(!loaded){const auto error=GetLastError();CloseHandle(file);throw std::runtime_error("Read installer placeholder for removal win32="+std::to_string(error));}
    const bool owned=size.QuadPart==static_cast<LONGLONG>(bytes.size()) && read==bytes.size() && std::equal(bytes.begin(),bytes.end(),Placeholder().begin());
    FILE_DISPOSITION_INFO disposition{TRUE};const bool removed=!owned || SetFileInformationByHandle(file,FileDispositionInfo,&disposition,sizeof(disposition))!=FALSE;
    const auto error=GetLastError();CloseHandle(file);
    if(!removed)throw std::runtime_error("Remove installer placeholder win32="+std::to_string(error));
    return owned;
}
inline bool RuntimeLibrary(const fs::path& path) {
    if(!fs::is_regular_file(path) || IsPlaceholder(path))return false;
    const auto image=ngx_package::Image(path).Inspect(path);
    // Architecture is a loader contract. Version and export variations are not
    // compatibility gates; the chosen backend owns actual feature validation.
    return image && image->dll && image->machine==IMAGE_FILE_MACHINE_AMD64;
}
struct Game {fs::path executable,library;};
inline std::wstring Lower(std::wstring value) {std::transform(value.begin(),value.end(),value.begin(),::towlower);return value;}
inline Game Discover(const fs::path& executable,const fs::path& loaded={}) {
    Game result{executable,{}};
    if(!loaded.empty() && RuntimeLibrary(loaded)){result.library=loaded;return result;}
    const auto directory=executable.parent_path(),adjacent=directory/library_name;
    if(RuntimeLibrary(adjacent)){result.library=adjacent;return result;}
    // Binaries/<platform>/game.exe is a standard project layout. Never walk
    // arbitrary ancestors up into a library/drive containing unrelated games.
    const auto binaries=directory.parent_path();
    const auto root=Lower(binaries.filename().native())==L"binaries"?binaries.parent_path():directory;
    std::vector<fs::path> candidates;
    for(auto it=fs::recursive_directory_iterator(root);it!=fs::recursive_directory_iterator();++it) {
        const auto attributes=GetFileAttributesW(it->path().c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES)throw fs::filesystem_error("Read game dependency attributes",it->path(),std::error_code(GetLastError(),std::system_category()));
        if(attributes&FILE_ATTRIBUTE_REPARSE_POINT){if(it->is_directory())it.disable_recursion_pending();continue;}
        if(Lower(it->path().filename().native())==library_name && RuntimeLibrary(it->path()))candidates.push_back(it->path());
    }
    std::sort(candidates.begin(),candidates.end(),[&](const auto& a,const auto& b){
        const auto ar=a.lexically_relative(root),br=b.lexically_relative(root);
        const auto ad=std::distance(ar.begin(),ar.end()),bd=std::distance(br.begin(),br.end());
        return ad!=bd?ad<bd:a.native()<b.native();
    });
    if(!candidates.empty())result.library=candidates.front();
    return result;
}
inline fs::path ModulePath(HMODULE module) {
    std::array<wchar_t,32768> path{};const auto length=GetModuleFileNameW(module,path.data(),static_cast<DWORD>(path.size()));
    if(!length || length>=path.size())throw std::runtime_error("Game dependency module path win32="+std::to_string(GetLastError()));
    return fs::path(std::wstring(path.data(),length));
}
inline Game CurrentGame() {
    Sleep(500);
    const auto executable=ModulePath(nullptr);
    const auto module=GetModuleHandleW(library_name);
    const auto loaded=module?ModulePath(module):fs::path{};
    Sleep(500);return Discover(executable,loaded);
}
inline std::string Version(const fs::path& path) {
    DWORD unused=0;const auto size=GetFileVersionInfoSizeW(path.c_str(),&unused);
    if(!size)return {}; // A version resource is optional, not a loader requirement.
    std::vector<unsigned char> bytes(size);
    if(!GetFileVersionInfoW(path.c_str(),0,size,bytes.data()))throw std::runtime_error("Read game dependency version win32="+std::to_string(GetLastError()));
    VS_FIXEDFILEINFO* info=nullptr;UINT length=0;
    if(!VerQueryValueW(bytes.data(),L"\\",reinterpret_cast<void**>(&info),&length) || length<sizeof(*info))throw std::runtime_error("Invalid game dependency version resource");
    return std::to_string(HIWORD(info->dwFileVersionMS))+"."+std::to_string(LOWORD(info->dwFileVersionMS))+"."+std::to_string(HIWORD(info->dwFileVersionLS))+"."+std::to_string(LOWORD(info->dwFileVersionLS));
}
inline std::string UtcMinute() {
    SYSTEMTIME now{};GetSystemTime(&now);char text[24]{};
    snprintf(text,sizeof(text),"%04u-%02u-%02uT%02u:%02uZ",now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute);return text;
}
enum class Action {unchanged,placeholder_created,placeholder_removed,library_copied};
struct Result {Action action=Action::unchanged;fs::path source;std::string version;};
inline Result Prepare(const fs::path& directory,const std::optional<Game>& game) {
    const auto target=directory/library_name;
    const bool placeholder=IsPlaceholder(target);
    // Never overwrite or remove any existing file that is not our exact text,
    // including a user's damaged/unsupported library. Preserve its diagnosis.
    if(fs::exists(target) && !placeholder)return {};
    if(!game) {
        if(placeholder)return {};
        const auto file=CreateFileW(target.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE)throw std::runtime_error("Create installer placeholder win32="+std::to_string(GetLastError()));
        DWORD written=0;const bool ok=WriteFile(file,Placeholder().data(),static_cast<DWORD>(Placeholder().size()),&written,nullptr)!=FALSE;
        const auto error=GetLastError();CloseHandle(file);
        if(!ok || written!=Placeholder().size())throw std::runtime_error("Write installer placeholder win32="+std::to_string(error));
        return {Action::placeholder_created,{},{}};
    }
    if(game->library.empty()) {
        if(placeholder && RemovePlaceholder(target))return {Action::placeholder_removed,{},{}};
        return {};
    }
    if(!RuntimeLibrary(game->library))throw std::runtime_error("Game DLSS library is not an x64 DLL: "+input_probe::Utf8(game->library.native()));
    const auto version=Version(game->library);
    const auto temporary=directory/(L"nvngx_dlss.dll.twmn-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L".tmp");
    fs::copy_file(game->library,temporary);
    // Publish without replace-existing: an installer-created file wins if it
    // appeared during the copy. Only the exact owned placeholder is retired.
    if(IsPlaceholder(target))RemovePlaceholder(target);
    if(!MoveFileExW(temporary.c_str(),target.c_str(),MOVEFILE_WRITE_THROUGH)) {
        const auto error=GetLastError();DeleteFileW(temporary.c_str());
        throw std::runtime_error("Publish game DLSS library win32="+std::to_string(error));
    }
    return {Action::library_copied,game->library,version};
}
}
