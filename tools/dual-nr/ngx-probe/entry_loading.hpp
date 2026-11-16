#pragma once
#include "package_inspection.hpp"
#include "entry_alias.hpp"
#include "runtime_configuration.hpp"
#include "replay_policy.hpp"
#include "../diagnostic_logging.hpp"

namespace ngx_entry {
inline void PrepareAlias(const std::filesystem::path& entry,const std::filesystem::path& source) {
    if(source.empty())return;
    if(std::filesystem::exists(entry)) {
        if(!std::filesystem::equivalent(entry,source)) {
            if(OwnedAliasSource(entry)!=source)throw std::runtime_error("Native entry alias conflicts with an existing file: "+input_probe::Utf8(entry.native()));
            if(!DeleteFileW(entry.c_str()))throw std::runtime_error("Native entry alias refresh path="+input_probe::Utf8(entry.native())+" win32="+std::to_string(GetLastError()));
        }
    }
    if(!std::filesystem::exists(entry)) {
        // Keep the module's original directory, dependencies and configuration
        // base. Never move, rename or overwrite the user-installed payload.
        if(!CreateHardLinkW(entry.c_str(),source.c_str(),nullptr))throw std::runtime_error("Native entry alias creation path="+input_probe::Utf8(entry.native())+" source="+input_probe::Utf8(source.native())+" win32="+std::to_string(GetLastError()));
        RecordAlias(entry,source);
    }
    std::cout<<"{\"event\":\"host_native_entry_alias\",\"path\":"<<std::quoted(input_probe::Utf8(entry.native()))<<",\"source\":"<<std::quoted(input_probe::Utf8(source.native()))<<",\"same_file\":true,\"tick_ms\":"<<GetTickCount64()<<"}"<<std::endl;
}
// A privately named ReShade runtime requires a config before DllMain can
// enable it. Respect an existing lane config; otherwise create only Twmn's
// minimal infrastructure config in the lane's declared writable directory.
inline void PrepareOwnedRuntime(const std::filesystem::path& runtime,const std::filesystem::path& package={}) {
    const auto image=ngx_package::Image(runtime).Inspect(runtime);
    if(!image || !image->ReShadeRuntime())return;
    const auto base=std::filesystem::current_path();const bool created=PrepareConfiguration(base,package);
    if(!SetEnvironmentVariableW(L"RESHADE_BASE_PATH_OVERRIDE",base.c_str())) {
        const auto error=GetLastError();throw std::runtime_error("Owned ReShade base path selection win32="+std::to_string(error));
    }
    std::cout<<"{\"event\":\"host_owned_runtime_configuration\",\"path\":"<<std::quoted(input_probe::Utf8(base.native()))<<",\"created\":"<<(created?"true":"false")<<",\"source\":\""<<(!created?"saved_lane_configuration":std::filesystem::is_regular_file(package/L"ReShade.ini")?"installed_package_configuration":"minimal_lane_configuration")<<"\",\"tick_ms\":"<<GetTickCount64()<<"}"<<std::endl;
}
// A module can serve several roles. Load it once and retain the module for the
// isolated host process lifetime, including plugin shutdown and detach.
struct Modules {
    struct Loaded {std::filesystem::path path;HMODULE module;};
    std::vector<Loaded> loaded;
    HMODULE Load(const std::filesystem::path& path,const char* role) {
        HMODULE module=nullptr;bool reused=false;
        for(const auto& item:loaded)if(std::filesystem::equivalent(item.path,path)){module=item.module;reused=true;break;}
        if(!module) {
            twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)<<"{\"event\":\"host_module_load_begin\",\"role\":"<<std::quoted(role)<<",\"path\":"<<std::quoted(input_probe::Utf8(path.native()))<<",\"tick_ms\":"<<GetTickCount64()<<"}"<<std::endl;
            module=LoadLibraryW(path.c_str());
            const auto error=GetLastError();
            if(!module) {
                twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::error)<<"{\"event\":\"host_module_load_failed\",\"role\":"<<std::quoted(role)<<",\"path\":"<<std::quoted(input_probe::Utf8(path.native()))<<",\"win32\":"<<error<<",\"tick_ms\":"<<GetTickCount64()<<"}"<<std::endl;
                throw std::runtime_error(std::string("Host module load role=")+role+" path="+input_probe::Utf8(path.native())+" win32="+std::to_string(error));
            }
            loaded.push_back({path,module});
        }
        std::wstring actual(32768,L'\0');const auto length=GetModuleFileNameW(module,actual.data(),static_cast<DWORD>(actual.size()));
        const auto path_error=length?length<actual.size()?ERROR_SUCCESS:ERROR_INSUFFICIENT_BUFFER:GetLastError();actual.resize(path_error?0:length);
        twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)<<"{\"event\":\"host_module_role\",\"role\":"<<std::quoted(role)<<",\"path\":"<<std::quoted(input_probe::Utf8(path.native()))<<",\"actual_path\":"<<std::quoted(input_probe::Utf8(actual))<<",\"actual_path_error\":"<<path_error<<",\"module\":"<<reinterpret_cast<uintptr_t>(module)<<",\"reused\":"<<(reused?"true":"false")<<",\"tick_ms\":"<<GetTickCount64()<<"}"<<std::endl;
        return module;
    }
};
inline std::filesystem::path ObservedSourceApiPath(const std::string& runtime) {
    const auto path=std::filesystem::path(ngx_environment::Wide(runtime));
    if(path.empty() || !path.is_absolute())throw std::runtime_error("Early source NGX call lacks its observed absolute API runtime path");
    return path;
}
inline HMODULE PrepareObservedSourceApi(Modules& modules,bool observed_early_input,ngx_replay::Policy policy,const std::string& runtime) {
    if(!observed_early_input || !ngx_replay::Enabled(policy,false))return nullptr;
    // The graphics backend chooses its initialization boundary before the first
    // feature creation; an entry DLL may redirect the returned library handle.
    return modules.Load(ObservedSourceApiPath(runtime),"source-game-api");
}
}
