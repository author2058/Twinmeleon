#pragma once
#include "environment.hpp"
#include "managed_host_image.hpp"
#include "../../../src/ui/workspace_runtime_files.hpp"
#include <set>

namespace ngx_environment::files {
namespace fs=std::filesystem;
using FieldsMap=std::map<std::string,std::string>;
inline fs::path Record(const fs::path& workspace,const std::string& id) {Id(id);return workspace/L"environments"/Wide(id)/L"environment.ini";}
inline void Write(const fs::path& path,const FieldsMap& fields) {
    WriteEnvironmentFields(path,fields);
}
inline FieldsMap ReadFields(const fs::path& workspace,const std::string& id) {return Fields(Record(workspace,id),"Environment");}
inline dependencies::Result PrepareDependencies(const fs::path& workspace,const std::string& id,const std::optional<dependencies::Game>& game) {
    const auto record=Record(workspace,id),root=record.parent_path();auto fields=ReadFields(workspace,id);
    // Only manage the environment folder created by Twmn, never a registered
    // external/shared package or another plugin's own installation directory.
    if(Resolve(workspace,Required(fields,"packageDirectory"))!=root)return {};
    const auto result=dependencies::Prepare(root,game);
    if(result.action==dependencies::Action::library_copied) {
        fields["dlssSource"]=input_probe::Utf8(result.source.native());fields["dlssVersion"]=result.version;fields["dlssPreparedUtc"]=dependencies::UtcMinute();Write(record,fields);
    }
    return result;
}
inline dependencies::Result PrepareForCurrentGame(const fs::path& workspace,const std::string& id) {
    const auto fields=ReadFields(workspace,id);const auto root=Record(workspace,id).parent_path();
    if(Resolve(workspace,Required(fields,"packageDirectory"))!=root)return {};
    const auto library=root/dependencies::library_name;
    if(fs::exists(library) && !dependencies::IsPlaceholder(library))return {};
    return PrepareDependencies(workspace,id,dependencies::CurrentGame());
}
inline bool Rename(const fs::path& workspace,const std::string& id,const std::string& name) {
    if(name.empty() || name.find_first_not_of(' ')==name.npos)throw std::runtime_error("Environment name cannot be empty");
    auto fields=ReadFields(workspace,id);if(fields["displayLabel"]==name)return false;
    fields["displayLabel"]=name;Write(Record(workspace,id),fields);return true;
}
inline std::string UniqueName(const std::vector<Environment>& entries,std::string base,bool copy) {
    if(copy && base.ends_with(')')) {
        const auto start=base.rfind(" (");
        if(start!=base.npos && start+2<base.size()-1 && base.find_first_not_of("0123456789",start+2)==base.size()-1)base.resize(start);
    }
    for(unsigned n=copy?2u:1u;;++n) {
        const auto name=base+(copy?" (":" ")+std::to_string(n)+(copy?")":"");
        if(std::none_of(entries.begin(),entries.end(),[&](const auto& entry){return entry.label==name;}))return name;
    }
}
inline Environment Create(const fs::path& workspace,const std::string& name,const std::optional<dependencies::Game>& game={}) {
    const auto host=twinmeleon::installation::runtime_root()/L"ngx-probe/Twinmeleon.NgxHost.exe";
    if(!fs::is_regular_file(host))throw std::runtime_error("Missing Twinmeleon host: "+input_probe::Utf8(host.native())+". Run Setup.bat to repair this installation.");
    fs::create_directories(workspace/L"environments");
    std::string id;fs::path root;
    for(unsigned n=1;;++n){id="plugin-"+std::to_string(n);root=workspace/L"environments"/Wide(id);if(fs::create_directory(root))break;}
    const auto relative=input_probe::Utf8(root.lexically_relative(workspace).native());
    Write(root/L"environment.ini",{{"format","2"},{"id",id},{"displayLabel",name},{"packageDirectory",relative},{"stateDirectory",relative}});
    ngx_managed::PrepareHostImage(host,root);
    PrepareDependencies(workspace,id,game);
    return Read(workspace,id);
}
inline void NoLinks(const fs::path& root) {
    const auto attributes=GetFileAttributesW(root.c_str());
    if(attributes==INVALID_FILE_ATTRIBUTES)throw fs::filesystem_error("Read environment path",root,std::error_code(GetLastError(),std::system_category()));
    if(attributes&FILE_ATTRIBUTE_REPARSE_POINT)throw std::runtime_error("Environment operation does not traverse linked folders: "+input_probe::Utf8(root.native()));
}
inline void CopyTree(const fs::path& source,const fs::path& target) {
    if(twinmeleon::ui::workspace_files::within(fs::weakly_canonical(source),fs::weakly_canonical(target)) || twinmeleon::ui::workspace_files::within(fs::weakly_canonical(target),fs::weakly_canonical(source)))throw std::runtime_error("Environment copy folders overlap");
    NoLinks(source);
    twinmeleon::ui::workspace_files::plan move{source,target,{}};
    for(const auto& item:fs::recursive_directory_iterator(source)) {
        NoLinks(item.path());const auto relative=item.path().lexically_relative(source);
        if(item.is_directory()){fs::create_directories(target/relative);continue;}
        if(!item.is_regular_file() || relative==L"environment.ini" || relative==L"Twinmeleon.NgxHost.exe" || !twinmeleon::ui::workspace_files::runtime_file(relative))continue;
        const auto destination=target/relative;fs::create_directories(destination.parent_path());
        fs::copy_file(item.path(),destination,fs::copy_options::overwrite_existing);
        if(relative.extension()==L".ini") {
            std::ifstream input(item.path(),std::ios::binary);if(!input)throw std::runtime_error("Cannot read copied environment configuration");
            const std::string original(std::istreambuf_iterator<char>(input),{});
            const auto changed=twinmeleon::ui::workspace_files::retarget_ini(original,relative,move);
            if(changed!=original){std::ofstream output(destination,std::ios::binary|std::ios::trunc);output.write(changed.data(),static_cast<std::streamsize>(changed.size()));if(!output)throw std::runtime_error("Cannot retarget copied environment configuration");}
        }
    }
}
inline Environment Duplicate(const fs::path& workspace,const std::string& id,const std::string& name,const std::optional<dependencies::Game>& game={}) {
    auto fields=ReadFields(workspace,id);const auto source=Resolve(workspace,Required(fields,"packageDirectory"));
    const auto state=fields["stateDirectory"].empty()?Record(workspace,id).parent_path():Resolve(workspace,fields["stateDirectory"]);
    // Copy the source installation before filling missing game dependencies;
    // otherwise seeding a large DLL first would immediately copy over it.
    auto result=Create(workspace,name);const auto target=result.working_directory;
    CopyTree(source,target);
    auto target_fields=ReadFields(workspace,result.id);
    Compatibility::Parse(fields).Store(target_fields);Write(Record(workspace,result.id),target_fields);
    if(fs::weakly_canonical(state)!=fs::weakly_canonical(source))CopyTree(state,target);
    if(dependencies::RuntimeLibrary(target/dependencies::library_name)) {
        auto copied=ReadFields(workspace,result.id);
        copied["dlssSource"]=fields.contains("dlssSource")?fields["dlssSource"]:input_probe::Utf8((source/dependencies::library_name).native());
        copied["dlssVersion"]=dependencies::Version(target/dependencies::library_name);copied["dlssPreparedUtc"]=dependencies::UtcMinute();Write(Record(workspace,result.id),copied);
    }
    ngx_managed::PrepareHostImage(twinmeleon::installation::runtime_root()/L"ngx-probe/Twinmeleon.NgxHost.exe",target);
    PrepareDependencies(workspace,result.id,game);
    return Read(workspace,result.id);
}
inline std::vector<fs::path> DeleteRoots(const fs::path& workspace,const std::string& id) {
    using twinmeleon::ui::workspace_files::within;
    const auto base=fs::canonical(workspace),record=Record(base,id),folder=record.parent_path();NoLinks(base/L"environments");NoLinks(folder);
    FieldsMap fields;
    try {fields=ReadFields(base,id);}
    catch(const std::runtime_error&) {
        // A broken descriptor is still deletable as an explicitly selected
        // registration folder. Never guess additional package paths from it.
        // Keep fields empty: only the known registration folder is considered.
    }
    std::vector<fs::path> peers;
    bool unknown_peer=false;
    for(const auto& item:fs::directory_iterator(base/L"environments")) {
        if(!item.is_directory() || item.path()==folder || !fs::is_regular_file(item.path()/L"environment.ini"))continue;
        peers.push_back(fs::weakly_canonical(item.path()));
        FieldsMap other;
        try {other=Fields(item.path()/L"environment.ini","Environment");}
        catch(const std::runtime_error&){unknown_peer=true;continue;}
        for(const auto* key:{"packageDirectory","stateDirectory"})if(const auto found=other.find(key);found!=other.end() && !found->second.empty())peers.push_back(fs::weakly_canonical(Resolve(base,found->second)));
    }
    std::vector<fs::path> roots{folder};
    for(const auto* key:{"packageDirectory","stateDirectory"})if(const auto found=fields.find(key);found!=fields.end() && !found->second.empty()) {
        const auto path=fs::weakly_canonical(Resolve(base,found->second));
        if(unknown_peer || path==folder || !fs::exists(path) || !within(base,path) || path==base)continue;
        const auto relative=path.lexically_relative(base);auto part=relative.begin();const auto first=*part;
        if(++part==relative.end() || first==L"runtimes" || first==L"ngx-probe" || first==L"logs" || first==L"compatibility" || first==L"sessions")continue;
        if(std::any_of(peers.begin(),peers.end(),[&](const auto& peer){return within(path,peer)||within(peer,path);} ))continue;
        if(std::none_of(roots.begin(),roots.end(),[&](const auto& root){return within(root,path);}))roots.push_back(path);
    }
    for(const auto& root:roots) {
        if(!within(base,root)||root==base)throw std::runtime_error("Environment deletion escapes its workspace");
        if(std::any_of(peers.begin(),peers.end(),[&](const auto& peer){return within(root,peer)||within(peer,root);}))throw std::runtime_error("Environment registration directory is shared; deletion stopped");
        NoLinks(root);for(const auto& item:fs::recursive_directory_iterator(root))NoLinks(item.path());
    }
    return roots;
}
inline void Erase(const fs::path& workspace,const std::string& id) {
    // The caller has retired the owning host. Do not mistake its return for
    // Windows having released all image/file handles in the same instant.
    Sleep(500);const auto roots=DeleteRoots(workspace,id);
    for(const auto& root:roots)for(const auto& item:fs::recursive_directory_iterator(root))if(item.is_regular_file()) {
        const HANDLE file=CreateFileW(item.path().c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE)throw std::runtime_error("Environment file is still in use or inaccessible: "+input_probe::Utf8(item.path().native())+"; win32="+std::to_string(GetLastError()));
        CloseHandle(file);
    }
    for(const auto& root:roots)fs::remove_all(root);
}
struct FocusScan {
    bool armed=false,blurred=false;
    void Arm(){armed=true;blurred=false;}
    bool Update(bool focused){if(!armed)return false;if(!focused)blurred=true;else if(blurred){armed=blurred=false;return true;}return false;}
};
}
