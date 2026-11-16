#pragma once
#include "environment.hpp"
#include <tlhelp32.h>
#include "../../../src/ui/workspace_runtime_files.hpp"

namespace ngx_environment::usage {
struct InspectionError : std::runtime_error {
    InspectionError(const char* operation,DWORD code):std::runtime_error(std::string(operation)+" win32="+std::to_string(code)){}
};
struct Conflict : std::runtime_error {
    std::string environment,game;
    DWORD host_pid;
    Conflict(const Environment& entry,std::string image,DWORD pid)
        :std::runtime_error("Plugin environment \""+entry.label+"\" is in use by "+(image.empty()?"another game":image)+" (host PID "+std::to_string(pid)+")"),
         environment(entry.label),game(std::move(image)),host_pid(pid){}
    std::string Message(bool chinese)const {
        if(chinese)return "插件环境“"+environment+"”正被"+(game.empty()?"其他游戏":"“"+game+"”")+"使用。请选择其他环境，或先在该游戏中卸载此插件。";
        return "Plugin environment \""+environment+"\" is in use by "+(game.empty()?"another game":game)+". Choose another environment or unload this plugin in that game.";
    }
};
struct Handle {
    HANDLE value=nullptr;
    explicit Handle(HANDLE handle):value(handle){}
    Handle(const Handle&)=delete;
    ~Handle(){if(value && value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
};
inline unsigned long long Created(HANDLE process) {
    FILETIME created{},exited{},kernel{},user{};
    if(!GetProcessTimes(process,&created,&exited,&kernel,&user))throw InspectionError("Read plugin process lifetime",GetLastError());
    return (static_cast<unsigned long long>(created.dwHighDateTime)<<32)|created.dwLowDateTime;
}
inline std::filesystem::path Image(HANDLE process) {
    std::wstring image(32768,L'\0');DWORD size=static_cast<DWORD>(image.size());
    if(!QueryFullProcessImageNameW(process,0,image.data(),&size)) {
        const auto code=GetLastError();
        if(WaitForSingleObject(process,0)==WAIT_OBJECT_0)return {};
        throw InspectionError("Read plugin process image",code);
    }
    image.resize(size);return image;
}
struct User { std::filesystem::path directory;std::string game;DWORD host_pid; };
inline std::vector<User> Users() {
    // Only Apply/startup calls this; no process walk belongs in the frame path.
    Sleep(500);
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));
    if(snapshot.value==INVALID_HANDLE_VALUE)throw InspectionError("Inspect plugin hosts",GetLastError());
    const auto self=GetCurrentProcessId();const auto self_created=Created(GetCurrentProcess());
    std::vector<User> result;
    PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);
    if(!Process32FirstW(snapshot.value,&entry)) {
        const auto code=GetLastError();if(code==ERROR_NO_MORE_FILES)return result;
        throw InspectionError("Read plugin host snapshot",code);
    }
    do {
        if(CompareStringOrdinal(entry.szExeFile,-1,L"Twinmeleon.NgxHost.exe",-1,TRUE)!=CSTR_EQUAL)continue;
        Handle host(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,entry.th32ProcessID));
        if(!host.value) {
            const auto code=GetLastError();if(code==ERROR_INVALID_PARAMETER)continue;
            throw InspectionError("Inspect plugin host",code);
        }
        if(WaitForSingleObject(host.value,0)==WAIT_OBJECT_0)continue;
        const auto created=Created(host.value);
        // A surviving host must not be mistaken for a new game that reused its parent's PID.
        if(entry.th32ParentProcessID==self && created>=self_created)continue;
        const auto image=Image(host.value);if(image.empty())continue;
        std::string game;
        Handle parent(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,entry.th32ParentProcessID));
        if(parent.value && WaitForSingleObject(parent.value,0)==WAIT_TIMEOUT && Created(parent.value)<=created)
            game=input_probe::Utf8(Image(parent.value).filename().native());
        result.push_back({image.parent_path(),std::move(game),entry.th32ProcessID});
    } while(Process32NextW(snapshot.value,&entry));
    const auto code=GetLastError();if(code!=ERROR_NO_MORE_FILES)throw InspectionError("Read plugin host snapshot",code);
    Sleep(500);
    return result;
}
inline void CheckWorkspace(const std::filesystem::path& source,const std::filesystem::path& target,const std::vector<User>& users) {
    for(const auto& user:users)if(twinmeleon::ui::workspace_files::within(source,user.directory)||twinmeleon::ui::workspace_files::within(target,user.directory)) {
        Environment entry;entry.label=input_probe::Utf8(user.directory.filename().native());
        throw Conflict(entry,user.game,user.host_pid);
    }
}
inline void Check(const Environment& entry,const std::vector<User>& users) {
    // Automatic hosts execute from their writable state root, including old hosts.
    // Shared read-only package/model locations are deliberately not compared.
    for(const auto& user:users)
        if(std::filesystem::equivalent(entry.working_directory,user.directory) ||
            (!entry.reshade_base.empty() && std::filesystem::equivalent(entry.reshade_base,user.directory)))
            throw Conflict(entry,user.game,user.host_pid);
}
inline void Check(const Session& selection) {
    if(selection.lanes.empty())return;
    const auto users=Users();for(const auto& entry:selection.lanes)Check(entry,users);
}
inline void Check(const Environment& entry) {Check(entry,Users());}
}
