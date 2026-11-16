#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#include "component_files.hpp"
#include "../discovery/preset_text_file.hpp"
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"uuid.lib")

namespace twinmeleon::installation {
namespace fs=std::filesystem;
inline std::wstring wide(std::string_view text) {
    if(text.size()>INT_MAX)throw std::runtime_error("Installation path exceeds Win32 UTF-8 range");
    const auto count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),nullptr,0);
    if(!text.empty() && !count)throw std::runtime_error("Installation configuration is not UTF-8");
    std::wstring result(count,L'\0');
    if(count)MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),result.data(),count);
    return result;
}
inline std::string utf8(std::wstring_view text) {
    if(text.size()>INT_MAX)throw std::runtime_error("Installation path exceeds Win32 Unicode range");
    const auto count=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),nullptr,0,nullptr,nullptr);
    if(!text.empty() && !count)throw std::runtime_error("Installation path is not valid Unicode");
    std::string result(count,'\0');
    if(count)WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),result.data(),count,nullptr,nullptr);
    return result;
}
struct ini {
    std::map<std::string,std::map<std::string,std::string>> sections;
    static ini parse(const std::string& text) {
        if(text.starts_with("\xef\xbb\xbf"))throw std::runtime_error("Twinmeleon installation settings require UTF-8 without BOM");
        wide(text);ini result;std::string line,section;std::istringstream input(text);
        while(std::getline(input,line)) {
            if(!line.empty()&&line.back()=='\r')line.pop_back();
            if(line.empty()||line[0]=='#'||line[0]==';')continue;
            if(line.front()=='['&&line.back()==']'){section=line.substr(1,line.size()-2);continue;}
            const auto split=line.find('=');
            if(section.empty()||split==std::string::npos||!split||!result.sections[section].emplace(line.substr(0,split),line.substr(split+1)).second)
                throw std::runtime_error("Invalid or duplicate Twinmeleon installation setting: "+line);
        }
        return result;
    }
    static ini read(const fs::path& path) {
        std::string text;if(!read_preset_text(path.c_str(),text))throw std::runtime_error("Cannot read Twinmeleon installation settings: "+utf8(path.native()));
        return parse(text);
    }
    std::string get(const std::string& section,const std::string& name)const {
        const auto s=sections.find(section);if(s==sections.end())return {};
        const auto item=s->second.find(name);return item==s->second.end()?std::string{}:item->second;
    }
    fs::path absolute(const std::string& section,const std::string& name)const {
        const fs::path value(wide(get(section,name)));
        if(value.empty()||!value.is_absolute())throw std::runtime_error("Twinmeleon installation requires an absolute path: "+section+"/"+name);
        return value.lexically_normal();
    }
    void save(const fs::path& path)const {
        const fs::path temporary=path.native()+L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
        std::ofstream output(temporary,std::ios::binary|std::ios::trunc);
        for(const auto& [section,fields]:sections){output<<'['<<section<<"]\n";for(const auto& [name,value]:fields)output<<name<<'='<<value<<'\n';}
        output.close();
        if(!output)throw std::runtime_error("Cannot save Twinmeleon settings: "+utf8(path.native()));
        if(!MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Cannot replace Twinmeleon settings: "+utf8(path.native())+", win32="+std::to_string(GetLastError()));
    }
};
inline fs::path module_directory(HMODULE module) {
    std::wstring path(32768,L'\0');const auto count=GetModuleFileNameW(module,path.data(),static_cast<DWORD>(path.size()));
    if(!count||count>=path.size())throw std::runtime_error("Twinmeleon module path unavailable, win32="+std::to_string(GetLastError()));
    path.resize(count);return fs::path(path).parent_path();
}
inline fs::path source_directory;
// Explicit embedding/test context, never another persisted user setting.
inline fs::path public_root_override;
inline fs::path public_root() {
    if(!public_root_override.empty())return public_root_override;
    static const auto root=[] {
        PWSTR directory=nullptr;const auto result=SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&directory);
        if(FAILED(result))throw std::runtime_error("Cannot locate LocalApplicationData, HRESULT="+std::to_string(result));
        const fs::path path=fs::path(directory)/L"Twinmeleon";CoTaskMemFree(directory);return path;
    }();
    return root;
}
inline fs::path game_directory() {return source_directory.empty()?module_directory(nullptr):source_directory;}
inline fs::path session_path(const fs::path& game) {return game/L"Twinmeleon.ini";}
inline fs::path session_path(HMODULE) {return session_path(game_directory());}
struct installed_product {
    fs::path runtime,settings,workspace;
    bool managed=false;
    static installed_product read(const fs::path& game,const fs::path& root=public_root()) {
        installed_product result{root/L"Runtime/current",root/L"Settings.ini",{},false};
        const auto marker=game/L"Twinmeleon.ini";
        if(fs::exists(marker)) {
            const auto config=ini::read(marker);
            if(config.sections.contains("Installation")) {
                if(config.get("Installation","format")!="1")throw std::runtime_error("Unsupported Twinmeleon installation settings: "+utf8(marker.native())+". Run Setup.bat again.");
                result.managed=true;
                if(!config.get("Installation","runtimeOverride").empty())result.runtime=config.absolute("Installation","runtimeOverride");
            }
        }
        if(fs::exists(result.settings)) {
            const auto common=ini::read(result.settings);
            if(common.get("General","format")!="1")throw std::runtime_error("Unsupported Twinmeleon shared settings: "+utf8(result.settings.native()));
            result.workspace=common.absolute("General","workspace");
        }
        return result;
    }
    void check(HMODULE addon=nullptr)const {
        if(!managed)return;
        for(const auto* relative:{L"addons/Twinmeleon.addon64",L"ngx-probe/Twinmeleon.NgxHost.exe",L"ngx-probe/TwinmeleonResources.addonfx",L"runtimes/reshade-6.8.0/Twinmeleon.ReShade.dll",L"compatibility/driver-info.bin"}) {
            const auto file=runtime/relative;
            if(!fs::is_regular_file(file))throw std::runtime_error("Twinmeleon runtime file is missing: "+utf8(file.native())+". Run Setup.bat to repair this installation.");
        }
        if(!fs::is_regular_file(settings))throw std::runtime_error("Twinmeleon shared settings are missing: "+utf8(settings.native())+". Run Setup.bat to repair this installation.");
        if(addon) {
            std::wstring path(32768,L'\0');const auto size=GetModuleFileNameW(addon,path.data(),static_cast<DWORD>(path.size()));
            if(!size || size>=path.size())throw std::runtime_error("Cannot identify the loaded Twinmeleon addon");
            path.resize(size);const fs::path image(path),expected=runtime/L"addons/Twinmeleon.addon64";
            if(!fs::equivalent(image,expected) && !same_component(expected,image))
                throw std::runtime_error("Loaded Twinmeleon addon does not match its runtime: "+utf8(image.native())+". Run Setup.bat to update this game.");
        }
    }
};
inline const installed_product& current() {
    if(!public_root_override.empty()) {
        static thread_local installed_product context;
        context=installed_product::read(game_directory(),public_root_override);return context;
    }
    static const auto value=installed_product::read(game_directory());
    return value;
}
// Standalone management runs from its own complete runtime, not a workspace marker.
inline fs::path execution_runtime_override;
inline fs::path runtime_root() {return execution_runtime_override.empty()?current().runtime:execution_runtime_override;}
}
