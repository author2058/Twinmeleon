#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>
#include <algorithm>
#include <functional>

namespace twinmeleon::ui::workspace_files {
namespace fs=std::filesystem;
inline bool equal(std::wstring_view a,std::wstring_view b) {
    std::wstring first(a),second(b);std::replace(first.begin(),first.end(),L'/',L'\\');std::replace(second.begin(),second.end(),L'/',L'\\');
    return CompareStringOrdinal(first.data(),static_cast<int>(first.size()),second.data(),static_cast<int>(second.size()),TRUE)==CSTR_EQUAL;
}
inline bool within(const fs::path& root,const fs::path& path) {
    const auto a=root.lexically_normal().native(),b=path.lexically_normal().native();
    return b.size()>=a.size() && equal(std::wstring_view(b).substr(0,a.size()),a) && (b.size()==a.size()||b[a.size()]==L'\\'||b[a.size()]==L'/');
}
inline bool runtime_file(const fs::path& path) {
    auto name=path.filename().native(),ext=path.extension().native();
    std::transform(name.begin(),name.end(),name.begin(),::towlower);std::transform(ext.begin(),ext.end(),ext.begin(),::towlower);
    for(const auto* excluded:{L".log",L".jsonl",L".dmp",L".pdb",L".obj",L".iobj",L".ipdb",L".lib",L".exp",L".tmp",L".bak",L".zip",L".7z",L".md",L".bat",L".ps1",L".sh"})if(ext==excluded)return false;
    if(name.starts_with(L"readme")||name.starts_with(L"read me")||name.starts_with(L"!! ")||name==L"smoke-result.json")return false;
    if(name==L"twinmeleon.inputreceiver.exe" || (ext==L".exe" && name!=L"twinmeleon.ngxhost.exe" && (name.find(L"test")!=name.npos||name.find(L"probe")!=name.npos)))return false;
    return true;
}
struct plan {fs::path source,target;std::vector<fs::path> files;};
inline plan make_plan(const fs::path& source,const fs::path& target,const std::vector<fs::path>& environment_roots) {
    plan result{fs::canonical(source),fs::weakly_canonical(fs::absolute(target)),{}};
    if(within(result.source,result.target)||within(result.target,result.source))throw std::runtime_error("Workspace folders must be separate, not the same folder or nested folders");
    std::set<fs::path> selected;
    const auto add=[&](const fs::path& path) {
        if(!within(result.source,path))return; // External package/state directories are not owned by this workspace.
        if(!runtime_file(path))return;
        const auto attributes=GetFileAttributesW(path.c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES)throw fs::filesystem_error("Read workspace file attributes",path,std::error_code(GetLastError(),std::system_category()));
        if(attributes&FILE_ATTRIBUTE_REPARSE_POINT)throw std::runtime_error("Linked workspace files require an explicit separate move");
        // Windows paths compare case-insensitively. lexically_relative would
        // invent '..' components when the same root was spelled with new case.
        selected.insert(fs::path(path.lexically_normal().native().substr(result.source.native().size()+1)));
    };
    const auto tree=[&](const fs::path& directory) {
        if(!fs::exists(directory)||!within(result.source,directory))return;
        const auto attributes=GetFileAttributesW(directory.c_str());
        if(attributes!=INVALID_FILE_ATTRIBUTES && (attributes&FILE_ATTRIBUTE_REPARSE_POINT))throw std::runtime_error("Linked workspace directories require an explicit separate move");
        for(const auto& entry:fs::recursive_directory_iterator(directory)) {
            const auto item_attributes=GetFileAttributesW(entry.path().c_str());
            if(item_attributes==INVALID_FILE_ATTRIBUTES)throw fs::filesystem_error("Read workspace item attributes",entry.path(),std::error_code(GetLastError(),std::system_category()));
            if((item_attributes&FILE_ATTRIBUTE_REPARSE_POINT)!=0)throw std::runtime_error("Linked workspace contents require an explicit separate move");
            if(entry.is_regular_file())add(entry.path());
        }
    };
    for(const auto* name:{L"environments",L"sessions"})tree(result.source/name);
    for(const auto& directory:environment_roots)tree(directory);
    for(const auto* name:{L"logs/Twinmeleon.Logging.ini"}) {
        const auto path=result.source/name;if(fs::is_regular_file(path))add(path);
    }
    result.files.assign(selected.begin(),selected.end());return result;
}
inline std::wstring wide(const std::string& text) {
    const auto size=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),nullptr,0);
    if(!size&&!text.empty())throw std::runtime_error("Workspace configuration is not UTF-8");
    std::wstring value(size,L'\0');MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),value.data(),size);return value;
}
inline std::string utf8(const std::wstring& text) {
    const auto size=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),nullptr,0,nullptr,nullptr);
    if(!size&&!text.empty())throw std::runtime_error("Workspace configuration contains invalid Unicode");
    std::string value(size,'\0');WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),value.data(),size,nullptr,nullptr);return value;
}
inline std::string retarget_ini(const std::string& bytes,const fs::path& relative,const plan& move) {
    auto filename=relative.filename().native();
    const bool owned=filename==L"environment.ini"||relative.begin()->native()==L"sessions";
    const bool reshade=filename.starts_with(L"ReShade")&&relative.extension()==L".ini";
    if(!owned&&!reshade)return bytes;
    auto text=wide(bytes);const auto from=move.source.native(),to=move.target.native();
    // Rewrite documented path fields, not arbitrary plugin-private values.
    for(size_t start=0;start<text.size();) {
        const auto end=text.find(L'\n',start),limit=end==text.npos?text.size():end;
        const auto separator=text.find(L'=',start);
        if(separator<limit) {
            const auto key=text.substr(start,separator-start);
            const bool path_key=owned?(key==L"packageDirectory"||key==L"stateDirectory"||key==L"workspace"):
                (key==L"AddonPath"||key==L"EffectSearchPaths"||key==L"TextureSearchPaths"||key==L"PresetPath"||key==L"StartupPresetPath"||key==L"SavePath");
            if(path_key) {
                auto value=text.substr(separator+1,limit-separator-1);
                for(size_t i=0;i+from.size()<=value.size();) {
                    if((i==0||value[i-1]==L','||value[i-1]==L';'||value[i-1]==L'"') && equal(std::wstring_view(value).substr(i,from.size()),from)
                        && (i+from.size()==value.size()||value[i+from.size()]==L'\\'||value[i+from.size()]==L'/'||value[i+from.size()]==L'\r'||value[i+from.size()]==L'"')) {
                        value.replace(i,from.size(),to);i+=to.size();
                    }else ++i;
                }
                text.replace(separator+1,limit-separator-1,value);
                start=separator+1+value.size()+(end==text.npos?0:1);continue;
            }
        }
        start=limit+(end==text.npos?0:1);
    }
    return utf8(text);
}
inline void copy_one(const plan& move,const fs::path& relative) {
    const auto source=move.source/relative,destination=move.target/relative;
    fs::create_directories(destination.parent_path());
    if(!within(move.target,fs::weakly_canonical(destination.parent_path())))throw std::runtime_error("Workspace destination resolves outside the chosen folder");
    const fs::path temporary=destination.native()+L".twmn-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L".tmp";
    if(!CopyFileW(source.c_str(),temporary.c_str(),TRUE))throw fs::filesystem_error("Copy workspace file",source,temporary,std::error_code(GetLastError(),std::system_category()));
    if(relative.extension()==L".ini") {
        std::ifstream input(temporary,std::ios::binary);const std::string before{std::istreambuf_iterator<char>(input),{}};
        if(input.bad())throw std::runtime_error("Read copied workspace INI failed");input.close();
        const auto after=retarget_ini(before,relative,move);
        if(after!=before) {
            std::ofstream output(temporary,std::ios::binary|std::ios::trunc);output.write(after.data(),static_cast<std::streamsize>(after.size()));output.close();
            if(!output)throw std::runtime_error("Write relocated workspace INI failed");
        }
    }
    // Replacing the directory entry never rewrites an existing hard-linked DLL.
    if(!MoveFileExW(temporary.c_str(),destination.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw fs::filesystem_error("Publish workspace file",temporary,destination,std::error_code(GetLastError(),std::system_category()));
}
struct result {size_t files=0;std::string cleanup_error;};
inline result transfer(const plan& move,const std::function<void()>& validate_and_commit) {
    Sleep(500); // All owning host process actions must have retired before file I/O.
    for(const auto& relative:move.files)copy_one(move,relative);
    validate_and_commit(); // Source files remain intact until the new session is valid and saved.
    result done;
    for(const auto& relative:move.files) {
        std::error_code error;
        if(fs::remove(move.source/relative,error))++done.files;
        else {done.cleanup_error="New workspace is active, but old runtime file was retained: "+utf8((move.source/relative).native())+": "+error.message();break;}
    }
    // Keep original directories, including empty ones and historical logs.
    return done;
}
}
