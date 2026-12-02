#pragma once
#include "package_inspection.hpp"
#include "entry_alias.hpp"
#include <cwctype>

// Select only a module for the caller contract already chosen by the host.
// This is not a classifier of a plugin's processing stage or resource needs.
namespace ngx_entry {
inline bool ProxyApi(const ngx_package::Module& module) {
    if(!module.dll || module.machine!=IMAGE_FILE_MACHINE_AMD64)return false;
    for(const auto* name:{"NVSDK_NGX_D3D12_Init_with_ProjectID","NVSDK_NGX_D3D12_CreateFeature",
        "NVSDK_NGX_D3D12_EvaluateFeature","NVSDK_NGX_D3D12_ReleaseFeature",
        "NVSDK_NGX_D3D12_DestroyParameters","NVSDK_NGX_D3D12_Shutdown1"})
        if(!module.Has(name))return false;
    // Which parameter factory is used depends on the source's actual creation.
    // Do not reject an entry merely because its unused factory is absent.
    return module.Has("NVSDK_NGX_D3D12_AllocateParameters") || module.Has("NVSDK_NGX_D3D12_GetCapabilityParameters");
}
struct Selection {std::filesystem::path path;std::string error;};
// Prefer installed Windows proxy contracts during automatic selection. They
// are hints, not admission rules for an explicitly selected native DLL.
inline const char* WindowsContract(const ngx_package::Module& module) {
    auto name=module.path.filename().wstring();
    std::transform(name.begin(),name.end(),name.begin(),[](wchar_t c){return std::towlower(c);});
    for(const auto& [file,entry]:std::initializer_list<std::pair<const wchar_t*,const char*>>{
        {L"dxgi.dll","CreateDXGIFactory1"},{L"d3d12.dll","D3D12CreateDevice"},
        {L"winmm.dll","PlaySoundW"},{L"version.dll","GetFileVersionInfoW"},
        {L"wininet.dll","InternetOpenW"},{L"winhttp.dll","WinHttpOpen"},
        {L"dbghelp.dll","SymInitialize"},{L"dinput8.dll","DirectInput8Create"}})
        if(name==file && module.Has(entry))return entry;
    return nullptr;
}
template<class Predicate> Selection Unique(const std::vector<ngx_package::Module>& modules,Predicate matches,const char* contract) {
    std::vector<std::filesystem::path> candidates;
    for(const auto& module:modules)if(module.machine==IMAGE_FILE_MACHINE_AMD64 && matches(module))candidates.push_back(module.path);
    if(candidates.size()==1)return {candidates[0],{}};
    std::string error=candidates.empty()?"No entry implements ":"Multiple entries implement ";
    error+=contract;
    for(const auto& path:candidates)error+="; "+input_probe::Utf8(path.native());
    return {{},error};
}
inline Selection Device(const std::filesystem::path& workspace,const std::filesystem::path& package,const std::string& api,bool separate_api) {
    if(api=="ngx-proxy" && !separate_api) {
        if(!std::filesystem::is_directory(package))return {{},"Package directory is missing: "+input_probe::Utf8(package.native())};
        return Unique(ngx_package::Inspect(package),[](const auto& m){return m.GraphicsProvider() && ProxyApi(m);},"D3D12 graphics + NGX proxy caller contract");
    }
    // Twmn owns this runtime directory. Never select a package's bundled
    // ReShade just because it was bundled by that package's installer.
    if(api=="ngx-proxy" || api=="ngx-driver" || api=="reshade-effects") {
        if(!std::filesystem::is_directory(workspace/L"runtimes"))return {{},"Owned runtime directory is missing: "+input_probe::Utf8((workspace/L"runtimes").native())};
        return Unique(ngx_package::Inspect(workspace/L"runtimes"),[](const auto& m){return m.GraphicsProvider() && m.ReShadeRuntime();},"owned D3D12 ReShade runtime");
    }
    return {{},"Unsupported host processing interface"};
}
struct ProxyRoles {
    std::filesystem::path bootstrap,device,api;
    std::string contract,error;
};
inline ProxyRoles NativeProxy(const std::filesystem::path& workspace,const std::filesystem::path& package) {
    if(!std::filesystem::is_directory(package))return {{},{},{},{},"Package directory is missing: "+input_probe::Utf8(package.native())};
    const auto modules=ngx_package::Inspect(package);
    const auto root=package.lexically_normal();
    const auto selected=Unique(modules,[&](const auto& m){return m.dll && !m.ReShadeRuntime() && m.path.parent_path().lexically_normal()==root && WindowsContract(m);},"installed Windows proxy startup contract");
    ProxyRoles result;result.error=selected.error;if(!result.error.empty())return result;
    result.bootstrap=selected.path;
    const auto& module=*std::find_if(modules.begin(),modules.end(),[&](const auto& m){return m.path==selected.path;});
    result.contract=WindowsContract(module);
    if((result.contract=="CreateDXGIFactory1" || result.contract=="D3D12CreateDevice") && module.GraphicsProvider())result.device=result.bootstrap;
    else {
        const auto owned=Device(workspace,package,"reshade-effects",false);
        result.device=owned.path;result.error=owned.error;if(!result.error.empty())return result;
    }
    if(ProxyApi(module))result.api=result.bootstrap;
    else {
        const auto api=Unique(modules,ProxyApi,"NGX proxy caller contract after native startup");
        result.api=api.path;result.error=api.error;
    }
    return result;
}

// A loading plan describes public startup/caller contracts. It does not decide
// whether a plugin processes early or late images, or certify any output.
struct Startup {
    std::filesystem::path entry,alias_source,device,api;
    std::string contract,error;
    std::vector<std::filesystem::path> candidates;
    bool needs_selection=false;
    bool reshade_ui=true;
};
inline bool Addon(const ngx_package::Module& module) {
    const auto extension=module.path.extension();
    return module.dll && module.machine==IMAGE_FILE_MACHINE_AMD64 && (extension==L".addon64" || extension==L".addon");
}
inline std::pair<const wchar_t*,const char*> AliasContract(const ngx_package::Module& module) {
    // Prefer a non-graphics entry so the owned ReShade remains the graphics
    // provider. An export only offers a name to try; DllMain may still reject it.
    for(const auto& pair:std::initializer_list<std::pair<const wchar_t*,const char*>>{
        {L"winmm.dll","PlaySoundW"},{L"version.dll","GetFileVersionInfoW"},
        {L"wininet.dll","InternetOpenW"},{L"winhttp.dll","WinHttpOpen"},
        {L"dbghelp.dll","SymInitialize"},{L"dinput8.dll","DirectInput8Create"},
        {L"dxgi.dll","CreateDXGIFactory1"},{L"d3d12.dll","D3D12CreateDevice"}})
        if(module.Has(pair.second))return pair;
    return {};
}
inline Startup Automatic(const std::filesystem::path& workspace,const std::filesystem::path& package,
    const std::filesystem::path& explicit_entry={},const std::filesystem::path& prepared_dependency={}) {
    Startup result;
    if(!std::filesystem::is_directory(package)){result.error="Package directory is missing: "+input_probe::Utf8(package.native());return result;}
    auto modules=ngx_package::Inspect(package);
    const auto root=package.lexically_normal();
    if(!prepared_dependency.empty()) {
        // The game library still belongs in the environment for the plugin to load.
        const auto is_dependency=[&](const auto& path){return _wcsicmp(path.c_str(),prepared_dependency.c_str())==0;};
        if(!explicit_entry.empty() && is_dependency(explicit_entry)) {
            result.error="The selected DLL is a game dependency. Install a plugin in this environment.";
            return result;
        }
        std::erase_if(modules,[&](const auto& module){return is_dependency(module.path);});
    }
    // The installed graphics runtime may own the package's native bootstrap.
    // Substituting our runtime loses that initialization; nested copies remain dependencies.
    const auto installed_runtime=[&](const auto& module){return module.machine==IMAGE_FILE_MACHINE_AMD64
        && module.path.parent_path().lexically_normal()==root && module.ReShadeRuntime() && module.GraphicsProvider();};
    const auto graphics=std::any_of(modules.begin(),modules.end(),installed_runtime)
        ?Unique(modules,installed_runtime,"installed ReShade graphics runtime")
        :Device(workspace,package,"reshade-effects",false);
    result.device=graphics.path;result.error=graphics.error;if(!result.error.empty())return result;
    std::vector<const ngx_package::Module*> installed,payloads,root_dlls;
    bool addons=false,reshade_effects=false;
    for(const auto& module:modules) {
        if(!module.dll || module.machine!=IMAGE_FILE_MACHINE_AMD64)continue;
        result.candidates.push_back(module.path.lexically_relative(root));
        addons|=Addon(module);
        if(module.path.parent_path().lexically_normal()!=root)continue;
        if(module.ReShadeRuntime()){reshade_effects|=module.GraphicsProvider();continue;}
        if(Addon(module))continue;
        root_dlls.push_back(&module);
        if(WindowsContract(module))installed.push_back(&module);
        else if(AliasContract(module).first)payloads.push_back(&module);
    }
    auto candidates=installed.empty()?payloads:installed;
    result.reshade_ui=addons || reshade_effects;
    if(!explicit_entry.empty()) {
        candidates.clear();
        for(const auto& module:modules)if(module.path==explicit_entry && module.dll && module.machine==IMAGE_FILE_MACHINE_AMD64)candidates.push_back(&module);
        if(candidates.empty()){result.error="Selected native startup entry is not a package DLL: "+input_probe::Utf8(explicit_entry.native());return result;}
    }
    else if(candidates.empty() && !addons && !reshade_effects)candidates=root_dlls;
    if(candidates.size()>1) {
        result.needs_selection=true;result.error="Could not automatically determine the plugin startup chain: multiple native startup entries";
        for(const auto* module:candidates)result.error+="; "+input_probe::Utf8(module->path.native());
        return result;
    }
    if(candidates.empty()) {
        if(addons)result.contract="ReShade add-on chain";
        else if(reshade_effects)result.contract="ReShade effects chain";
        else if(!result.candidates.empty()) {result.needs_selection=true;result.error="Could not automatically determine the plugin startup chain: no native startup entry";}
        else result.error="No supported native Windows proxy or ReShade add-on startup entry: "+input_probe::Utf8(package.native());
        return result;
    }
    auto module=*candidates[0];
    if(module.ReShadeRuntime() || Addon(module)) {
        result.reshade_ui=true;
        if(module.ReShadeRuntime() && module.GraphicsProvider())result.device=module.path;
        result.contract=module.ReShadeRuntime()?"ReShade effects chain":"ReShade add-on chain";return result;
    }
    const auto [basename,alias_contract]=AliasContract(module);
    if(!WindowsContract(module) && basename) {
        result.entry=module.path.parent_path()/basename;result.alias_source=module.path;result.contract=alias_contract;
    } else {
        result.entry=module.path;const auto contract=WindowsContract(module);result.contract=contract?contract:"Native DLL process attach";
        result.alias_source=OwnedAliasSource(module.path);
        if(!result.alias_source.empty()) {
            if(!std::filesystem::is_regular_file(result.alias_source)){result.error="Native entry alias source is missing: "+input_probe::Utf8(result.alias_source.native());return result;}
            const auto current=ngx_package::Image(result.alias_source).Inspect(result.alias_source);
            if(!current || (contract && !current->Has(contract))){result.error="Native entry alias source no longer exposes its Windows startup contract: "+input_probe::Utf8(result.alias_source.native());return result;}
            module=*current;
        }
    }
    // The external proxy implements the game's NGX caller interface. Add-on
    // internal models are not caller providers and remain owned by the add-on.
    if(ProxyApi(module))result.api=result.entry;
    return result;
}
}
