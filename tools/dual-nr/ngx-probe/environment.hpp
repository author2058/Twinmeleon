#pragma once
#include "environment_compatibility.hpp"
#include <windows.h>
#include "../input-probe/host_environment.hpp"
#include "../../../src/discovery/preset_text_file.hpp"
#include "../../../src/installation/product_paths.hpp"
#include "entry_selection.hpp"
#include "environment_dependencies.hpp"
#include "replay_policy.hpp"
#include <array>
#include <filesystem>
#include <map>
#include <sstream>
#include <algorithm>
#include <optional>
#include <cstdio>
#include <cerrno>
#include <memory>
#include <system_error>
#include <exception>
#include <functional>

// Small UTF-8 environment/session description shared by the helper and add-on.
// It describes paths and public interfaces, never plugin-private parameters.
namespace ngx_environment {
inline std::wstring Wide(std::string_view text) {
    if(text.empty()) return {};
    if(text.size()>INT_MAX) throw std::runtime_error("Environment text exceeds Win32 conversion range");
    const auto size=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),nullptr,0);
    if(!size) throw std::runtime_error("Environment text is not UTF-8");
    std::wstring result(size,L'\0');
    if(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),result.data(),size)!=size) throw std::runtime_error("Environment UTF-8 conversion failed");
    return result;
}
inline std::map<std::string,std::string> FieldsText(const std::string& text,const char* section) {
    if(text.starts_with("\xef\xbb\xbf")) throw std::runtime_error("Environment descriptions require UTF-8 without BOM");
    Wide(text);
    std::istringstream stream(text); std::string line; bool header=false;
    std::map<std::string,std::string> fields;
    while(std::getline(stream,line)) {
        if(!line.empty() && line.back()=='\r') line.pop_back();
        if(line.empty() || line[0]==';' || line[0]=='#') continue;
        if(!header) { if(line!=std::string("[")+section+"]") throw std::runtime_error("Unexpected environment description section"); header=true; continue; }
        const auto split=line.find('=');
        if(split==std::string::npos || !split || !fields.emplace(line.substr(0,split),line.substr(split+1)).second) throw std::runtime_error("Invalid or duplicate environment field");
        for(const auto c:line) if(static_cast<unsigned char>(c)<32) throw std::runtime_error("Control character in environment field");
    }
    if(!header || (fields["format"]!="1" && !(std::string_view(section)=="Environment" && fields["format"]=="2"))) throw std::runtime_error("Unsupported environment description format");
    return fields;
}
inline std::pair<size_t,size_t> SectionRange(std::string_view text,std::string_view section) {
    size_t begin=std::string_view::npos,end=text.size();bool selected=false;
    const std::string header="["+std::string(section)+"]";
    for(size_t offset=0;offset<text.size();) {
        const auto newline=text.find('\n',offset);
        auto line=text.substr(offset,(newline==text.npos?text.size():newline)-offset);
        if(line.ends_with('\r'))line.remove_suffix(1);
        if(line.starts_with('[')) {
            if(selected)end=offset;
            selected=line==header;
            if(selected){if(begin!=text.npos)throw std::runtime_error("Duplicate environment description section");begin=offset;}
        }
        offset=newline==text.npos?text.size():newline+1;
    }
    return {begin,end};
}
inline std::map<std::string,std::string> Fields(const std::filesystem::path& path,const char* section,bool separated_sections=false) {
    std::string text;
    FILE* file=nullptr;
    const auto opened=_wfopen_s(&file,path.c_str(),L"rb");
    const auto operation="Read configuration file: "+input_probe::Utf8(path.native());
    if(opened)throw std::system_error(opened,std::generic_category(),operation);
    const std::unique_ptr<FILE,decltype(&std::fclose)> input(file,&std::fclose);
    std::array<char,4096> bytes;
    for(;;) {
        const auto count=std::fread(bytes.data(),1,bytes.size(),input.get());text.append(bytes.data(),count);
        if(count<bytes.size()) {
            if(std::ferror(input.get()))throw std::system_error(errno,std::generic_category(),operation);
            break;
        }
    }
    if(separated_sections) {
        if(text.starts_with("\xef\xbb\xbf"))throw std::runtime_error("Environment descriptions require UTF-8 without BOM");
        Wide(text);
        const auto [begin,end]=SectionRange(text,section);
        if(begin==text.npos)throw std::runtime_error("Missing environment description section");
        text=text.substr(begin,end-begin);
    }
    return FieldsText(text,section);
}
inline std::string Required(const std::map<std::string,std::string>& fields,const char* key) {
    const auto found=fields.find(key);
    if(found==fields.end() || found->second.empty()) throw std::runtime_error(std::string("Missing environment field: ")+key);
    return found->second;
}
inline void WriteEnvironmentFields(const std::filesystem::path& path,const std::map<std::string,std::string>& fields) {
    std::string text="[Environment]\n";
    for(const auto& [key,value]:fields) {
        Wide(value);
        if(key.empty() || key.find_first_of("=\r\n")!=key.npos || std::any_of(value.begin(),value.end(),[](unsigned char c){return c<32;}))throw std::runtime_error("Environment name or value contains a control character");
        text+=key+"="+value+"\n";
    }
    const std::filesystem::path temporary=path.native()+L".tmp";
    std::ofstream output(temporary,std::ios::binary|std::ios::trunc);output.write(text.data(),static_cast<std::streamsize>(text.size()));output.close();
    if(!output)throw std::runtime_error("Environment description write failed: "+input_probe::Utf8(path.native()));
    if(!MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Environment description replace win32="+std::to_string(GetLastError()));
}
inline Compatibility ReadCompatibility(const std::filesystem::path& record) {
    return Compatibility::Parse(Fields(record,"Environment"));
}
inline void SaveCompatibility(const std::filesystem::path& record,const Compatibility& settings) {
    auto fields=Fields(record,"Environment");settings.Store(fields);WriteEnvironmentFields(record,fields);
}
inline void Id(std::string_view id) {
    if(id.empty() || id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_")!=std::string_view::npos) throw std::runtime_error("Invalid environment ID");
}
inline std::filesystem::path Resolve(const std::filesystem::path& workspace,const std::string& value) {
    if(value.empty()) return {};
    const std::filesystem::path path(Wide(value));
    return (path.is_absolute()?path:workspace/path).lexically_normal();
}
struct Environment {
    Compatibility compatibility;
    bool replay_configured=false;
    std::string id,label,graphics_api,input_interface,api_interface,driver_shutdown_abi;
    std::string entry_error;
    bool device_proxy_discovered=false,automatic_startup=false,reshade_ui=true;
    std::string startup_contract;
    bool needs_entry_selection=false,uninitialized=false;
    std::vector<std::filesystem::path> startup_candidates;
    std::filesystem::path package_directory,working_directory,helper,bootstrap_entry,entry_alias_source,device_proxy,api_runtime,reshade_base,driver_map;
    bool DriverApi() const { return api_interface=="ngx-driver"; }
    bool EffectsApi() const { return api_interface=="reshade-effects"; }
    bool LateInput() const { return input_interface=="ReShade"; }
    bool JointInput() const { return input_interface=="NGX+ReShade"; }
    bool SameHost(const Environment& other) const {
        return input_interface==other.input_interface && api_interface==other.api_interface && automatic_startup==other.automatic_startup
            && driver_shutdown_abi==other.driver_shutdown_abi && package_directory==other.package_directory && working_directory==other.working_directory
            && helper==other.helper && bootstrap_entry==other.bootstrap_entry && entry_alias_source==other.entry_alias_source
            && device_proxy==other.device_proxy && api_runtime==other.api_runtime && reshade_base==other.reshade_base && driver_map==other.driver_map
            && compatibility==other.compatibility && reshade_ui==other.reshade_ui;
    }
    std::string UnavailableReason(bool choosing_entry=false) const {
        if(!entry_error.empty() && !(choosing_entry && needs_entry_selection))return entry_error;
        if(graphics_api!="D3D12" || (input_interface!="NGX" && !LateInput() && !JointInput())) return "Unsupported graphics or input interface";
        if(LateInput() && !EffectsApi()) return "ReShade input currently requires the ReShade effects host";
        if(api_interface!="ngx-proxy" && !DriverApi() && !EffectsApi()) return "Unsupported host processing interface";
        for(const auto& file:{helper,device_proxy}) if(!std::filesystem::is_regular_file(file)) return "Helper or device provider is missing";
        if(!bootstrap_entry.empty() && !std::filesystem::is_regular_file(entry_alias_source.empty()?bootstrap_entry:entry_alias_source))return "Selected native startup entry is missing";
        for(const auto& directory:{package_directory,working_directory}) if(!std::filesystem::is_directory(directory)) return "Package or working directory is missing";
        if(!api_runtime.empty() && !(api_runtime==bootstrap_entry && !entry_alias_source.empty()) && !std::filesystem::is_regular_file(api_runtime)) return "Selected NGX runtime is missing";
        if(DriverApi() && api_runtime.empty()) return "NGX driver interface requires an API runtime";
        if(DriverApi() && (driver_map.empty() || !std::filesystem::is_regular_file(driver_map))) return "NGX driver mapping is missing";
        if(!driver_shutdown_abi.empty() && (!EffectsApi() || driver_shutdown_abi!="device-only")) return "Unsupported driver shutdown caller interface";
        if(!driver_shutdown_abi.empty() && (api_runtime.empty() || driver_map.empty() || !std::filesystem::is_regular_file(driver_map))) return "Driver shutdown adapter requires an API runtime and mapping";
        return {};
    }
};
inline bool HostOnlyInstallation(const std::filesystem::path& directory) {
    if(!std::filesystem::is_regular_file(directory/L"Twinmeleon.NgxHost.exe"))return false;
    for(const auto& file:std::filesystem::recursive_directory_iterator(directory)) {
        // A prepared SR library is an environment dependency, not an installed
        // plugin. The exact installer placeholder has the same onboarding role.
        if(file.path()==directory/dependencies::library_name && (dependencies::IsPlaceholder(file.path()) || dependencies::RuntimeLibrary(file.path())))continue;
        auto extension=file.path().extension().wstring();std::transform(extension.begin(),extension.end(),extension.begin(),::towlower);
        if(file.is_regular_file() && (extension==L".dll"||extension==L".addon"||extension==L".addon64"||extension==L".asi"||extension==L".fx"))return false;
    }
    return true;
}
inline bool ConfiguredReShadeEffects(const std::filesystem::path& state,const std::filesystem::path& package) {
    const auto path=std::filesystem::is_regular_file(state/L"ReShade.ini")?state/L"ReShade.ini":package/L"ReShade.ini";
    if(!std::filesystem::is_regular_file(path))return false;
    std::string text;
    if(!twinmeleon::read_preset_text(path.c_str(),text))throw std::runtime_error("ReShade configuration cannot be read: "+input_probe::Utf8(path.native()));
    std::istringstream lines(text);std::string line;bool general=false;
    while(std::getline(lines,line)) {
        if(!line.empty() && line.back()=='\r')line.pop_back();
        if(line.starts_with('['))general=line=="[GENERAL]";
        if(general && line.starts_with("EffectSearchPaths="))return line.substr(18).find_first_not_of(" ,\t")!=std::string::npos;
    }
    return false;
}
inline Environment Read(const std::filesystem::path& workspace,const std::string& id,const std::string& startup_entry={},const std::filesystem::path& runtime_override={}) {
    Id(id); auto fields=Fields(workspace/L"environments"/Wide(id)/L"environment.ini","Environment");
    if(fields["format"]!="2")throw std::runtime_error("Legacy environment "+id+" requires migration to automatic format 2");
    for(const auto& [key,value]:fields) {
        if(key!="format" && key!="id" && key!="displayLabel" && key!="plugin" && key!="fork" && key!="version" && key!="provider" && key!="packageDirectory" && key!="stateDirectory" && key!="dlssSource" && key!="dlssVersion" && key!="dlssPreparedUtc" && key!="ngxReplay" && key!="nativeObjectQuery")
            throw std::runtime_error("Environment "+id+" contains unsupported override: "+key);
    }
    Environment result;
    result.compatibility=Compatibility::Parse(fields);result.replay_configured=fields.contains("ngxReplay");
    result.id=Required(fields,"id"); if(result.id!=id) throw std::runtime_error("Environment ID differs from its directory");
    // Legacy plugin/fork/version/provider keys are ignored. The editable
    // environment label is the sole display name; public entry discovery owns
    // actual runtime roles, not manually supplied package metadata.
    result.label=fields["displayLabel"].empty()?id:fields["displayLabel"];
    result.graphics_api="D3D12";result.automatic_startup=true;
    result.package_directory=Resolve(workspace,Required(fields,"packageDirectory"));
    result.working_directory=fields["stateDirectory"].empty()?workspace/L"environments"/Wide(id):Resolve(workspace,fields["stateDirectory"]);
    const auto runtime=runtime_override.empty()?twinmeleon::installation::runtime_root():runtime_override;
    result.helper=runtime/L"ngx-probe"/L"Twinmeleon.NgxHost.exe";result.driver_map=runtime/L"compatibility"/L"driver-info.bin";
    const auto entry=Wide(startup_entry);if(std::filesystem::path(entry).is_absolute())throw std::runtime_error("Startup entry must be a package-relative selection");
    const auto own_directory=workspace/L"environments"/Wide(id);
    std::filesystem::path prepared_dependency;
    if(result.package_directory==own_directory) {
        const std::filesystem::path source(Wide(fields["dlssSource"]));
        const auto library=result.package_directory/dependencies::library_name;
        // An installer can replace this exact filename. The old source record
        // only excludes it while the current contents still match that source.
        if(source.is_absolute() && std::filesystem::is_regular_file(source) &&
            twinmeleon::installation::same_component(source,library))prepared_dependency=library;
    }
    const auto selected=ngx_entry::Automatic(runtime,result.package_directory,
        startup_entry.empty()?std::filesystem::path{}:(result.package_directory/entry).lexically_normal(),prepared_dependency);
    result.bootstrap_entry=selected.entry;result.entry_alias_source=selected.alias_source;result.startup_contract=selected.contract;result.entry_error=selected.error;
    result.startup_candidates=selected.candidates;result.needs_entry_selection=selected.needs_selection;
    result.reshade_ui=selected.reshade_ui || ConfiguredReShadeEffects(result.working_directory,result.package_directory);
    // Only a managed, host-only directory is an uninitialized installation.
    // An installed but unsupported DLL remains an error, not onboarding.
    result.uninitialized=selected.error.starts_with("No supported native Windows proxy or ReShade add-on startup entry:")
        && result.package_directory==own_directory && result.working_directory==own_directory && HostOnlyInstallation(own_directory);
    result.device_proxy=selected.device;result.device_proxy_discovered=true;result.api_runtime=selected.api;
    result.api_interface=selected.api.empty()?"reshade-effects":"ngx-proxy";result.input_interface="NGX+ReShade";
    result.reshade_base=result.working_directory;
    return result;
}
inline void Print(const Environment& entry,std::ostream& output=std::cout) {
    const auto reason=entry.UnavailableReason();
    output<<"{\"id\":"<<std::quoted(entry.id)<<",\"displayLabel\":"<<std::quoted(entry.label)
        <<",\"graphicsApi\":"<<std::quoted(entry.graphics_api)<<",\"inputInterface\":"<<std::quoted(entry.input_interface)<<",\"apiInterface\":"<<std::quoted(entry.api_interface)<<",\"driverShutdownAbi\":"<<std::quoted(entry.driver_shutdown_abi)
        <<",\"ngxReplay\":"<<std::quoted(ngx_replay::Name(entry.compatibility.replay))<<",\"nativeObjectQuery\":"<<(entry.compatibility.native_object_query?"true":"false")<<",\"compatibilitySource\":\"environment.ini\"";
    for(const auto& [name,path]:std::initializer_list<std::pair<const char*,std::filesystem::path>>{{"packageDirectory",entry.package_directory},{"workingDirectory",entry.working_directory},{"helperExe",entry.helper},{"bootstrapEntry",entry.bootstrap_entry},{"entryAliasSource",entry.entry_alias_source},{"deviceProxy",entry.device_proxy},{"apiRuntime",entry.api_runtime},{"reshadeBasePath",entry.reshade_base},{"driverMap",entry.driver_map}})
        output<<",\""<<name<<"\":"<<std::quoted(input_probe::Utf8(path.native()));
    output<<",\"reshadeUi\":"<<(entry.reshade_ui?"true":"false");
    output<<",\"automaticStartup\":true,\"startupContract\":"<<std::quoted(entry.startup_contract)<<",\"deviceProxySource\":\"public_export_discovery\",\"helperSource\":\"workspace_product\",\"configurationSource\":\"lane_state_directory\",\"driverMapSource\":\"workspace_compatibility\",\"needsEntrySelection\":"<<(entry.needs_entry_selection?"true":"false")<<",\"startupCandidates\":[";
    bool first=true;for(const auto& path:entry.startup_candidates){if(!first)output<<',';first=false;output<<std::quoted(input_probe::Utf8(path.native()));}
    output<<"],\"available\":"<<(reason.empty()?"true":"false")<<",\"uninitialized\":"<<(entry.uninitialized?"true":"false")<<",\"reason\":"<<std::quoted(reason)<<",\"pluginExecution\":false}";
}
struct SessionLane : Environment { unsigned slot=0; };
struct SelectionConflict : std::runtime_error {
    SelectionConflict():std::runtime_error("A and B require independent writable environments"){}
};
struct LaneConfigurationError : std::runtime_error,std::nested_exception {
    unsigned slot;
    std::string id;
    std::filesystem::path path;
    LaneConfigurationError(unsigned lane,const std::string& environment,const std::filesystem::path& file,const std::string& cause)
        :std::runtime_error("Lane "+std::string(1,char('A'+lane))+" ("+environment+"), "+input_probe::Utf8(file.native())+": "+cause),
         slot(lane),id(environment),path(file){}
};
struct Session {
    std::filesystem::path workspace;
    // Selection enumeration is dense; normal runtime transport retains A/B slots.
    std::vector<SessionLane> lanes;
    std::array<ngx_replay::Policy,2> replay{};
    std::array<std::string,2> startup_entry{};
    bool synchronous_startup=false;
    bool AsynchronousStartup(bool diagnostic_sync=false)const{return !synchronous_startup&&!diagnostic_sync;}
    bool SynchronousRetirement(const Session& next,bool diagnostic_sync=false)const {
        return !AsynchronousStartup(diagnostic_sync)||!next.AsynchronousStartup(diagnostic_sync);
    }
    Session Unloaded()const {auto result=*this;result.lanes.clear();return result;}
    Session Runnable()const {
        auto result=*this;
        std::erase_if(result.lanes,[](const auto& lane){return !lane.entry_error.empty();});
        return result;
    }
    int Index(unsigned slot) const {
        for(size_t i=0;i<lanes.size();++i) if(lanes[i].slot==slot)return static_cast<int>(i);
        return -1;
    }
    std::string Id(unsigned slot) const {const auto i=Index(slot);return i<0?"":lanes[i].id;}
    unsigned Changes(const Session& other) const {
        unsigned changed=0;
        for(unsigned slot=0;slot<2;++slot) {
            const auto a=Index(slot),b=other.Index(slot);
            if((a<0)!=(b<0) || ((a>=0 || b>=0) && synchronous_startup!=other.synchronous_startup) || (a>=0 && b>=0 && (workspace!=other.workspace || replay[slot]!=other.replay[slot] || !lanes[a].SameHost(other.lanes[b]))))changed|=1u<<slot;
        }
        return changed;
    }
    bool SameChoices(std::string_view a,std::string_view b,const std::array<ngx_replay::Policy,2>& policies,
        const std::array<std::string,2>& entries,bool synchronous)const {
        // UI edits are already in memory. Do not rediscover package files just
        // to learn that the user has not changed any selection or setting.
        return Id(0)==a && Id(1)==b && replay==policies && startup_entry==entries && synchronous_startup==synchronous;
    }
    bool SameConfiguration(const Session& other)const {
        return workspace==other.workspace && SameChoices(other.Id(0),other.Id(1),other.replay,other.startup_entry,other.synchronous_startup) && !Changes(other);
    }
};
using LaneConfigurationFailure=std::function<void(const LaneConfigurationError&)>;
inline void LoadSessionLane(SessionLane& lane,Session& session,const std::filesystem::path& runtime={},
    const LaneConfigurationFailure& report={},std::optional<std::string_view> legacy_replay={}) {
    const auto id=lane.id;
    try {
        static_cast<Environment&>(lane)=Read(session.workspace,id,session.startup_entry[lane.slot],runtime);
        if(legacy_replay && !lane.replay_configured) {
            lane.compatibility.replay=ngx_replay::Parse(*legacy_replay);
            SaveCompatibility(session.workspace/L"environments"/Wide(id)/L"environment.ini",lane.compatibility);
            lane.replay_configured=true;
        }
        session.replay[lane.slot]=lane.compatibility.replay;
        // Inspection callers may examine incomplete installations. Runtime
        // loading validates each lane before declaring an input consumer.
        if(report)if(const auto reason=lane.UnavailableReason();!reason.empty())throw std::runtime_error(reason);
    } catch(const std::runtime_error& cause) {
        const LaneConfigurationError error(lane.slot,id,session.workspace/L"environments"/Wide(id)/L"environment.ini",cause.what());
        if(!report)throw error;
        lane.entry_error=error.what();report(error);
    }
}
inline void ValidateLaneSlots(const Session& session) {
    if(session.lanes.size()>2) throw std::runtime_error("Only two session lanes are implemented");
    if(std::any_of(session.lanes.begin(),session.lanes.end(),[](const auto& lane){return lane.slot>1;}) || (session.lanes.size()==2 && (session.lanes[0].slot!=0 || session.lanes[1].slot!=1)))throw std::runtime_error("Invalid session lane assignment");
}
inline void Validate(const Session& session) {
    ValidateLaneSlots(session);
    for(const auto& entry:session.lanes) {
        const auto reason=entry.UnavailableReason();
        if(!reason.empty()) throw std::runtime_error("Environment "+entry.id+": "+reason);
    }
    if(session.lanes.size()==2) {
        const auto& a=session.lanes[0]; const auto& b=session.lanes[1];
        // Package/model files may be shared. These declared writable roots must
        // remain independent; this does not certify all plugin file accesses.
        if(a.id==b.id || std::filesystem::equivalent(a.working_directory,b.working_directory)
            || (!a.reshade_base.empty() && !b.reshade_base.empty() && std::filesystem::equivalent(a.reshade_base,b.reshade_base)))
            throw SelectionConflict();
    }
}
inline void ValidateRuntime(Session& session,const LaneConfigurationFailure& report) {
    ValidateLaneSlots(session);
    // Saved choices retain their errors; only runnable lanes own live hosts.
    for(auto& lane:session.lanes)if(lane.entry_error.empty()) {
        if(const auto reason=lane.UnavailableReason();!reason.empty()) {
            const LaneConfigurationError error(lane.slot,lane.id,session.workspace/L"environments"/Wide(lane.id)/L"environment.ini",reason);
            lane.entry_error=error.what();report(error);
        }
    }
    Validate(session.Runnable());
}
inline Session Select(const std::filesystem::path& workspace,const std::string& a,const std::string& b,std::array<std::string,2> startup_entry={},bool synchronous_startup=false) {
    Session result{workspace,{},{},startup_entry,synchronous_startup};
    const std::string ids[]{a,b};
    for(unsigned slot=0;slot<2;++slot)if(!ids[slot].empty()) {
        SessionLane lane;lane.id=lane.label=ids[slot];lane.slot=slot;
        LoadSessionLane(lane,result);result.lanes.push_back(std::move(lane));
    }
    Validate(result); return result;
}
inline std::vector<Environment> List(const std::filesystem::path& workspace) {
    std::vector<Environment> result;
    if(!std::filesystem::exists(workspace/L"environments"))return result;
    for(const auto& file:std::filesystem::directory_iterator(workspace/L"environments"))
        if(file.is_directory() && std::filesystem::is_regular_file(file.path()/L"environment.ini")) {
            const auto id=input_probe::Utf8(file.path().filename().native());
            try {result.push_back(Read(workspace,id));}
            catch(const std::runtime_error& error) {
                // A catalog row owns malformed user configuration/installation
                // diagnostics. Keep the exact failure visible, not an empty list.
                Environment invalid;invalid.id=invalid.label=id;invalid.entry_error=error.what();result.push_back(std::move(invalid));
            }
        }
    std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){return a.id<b.id;});
    return result;
}
inline void Save(const std::filesystem::path& path,const Session& session) {
    Validate(session);
    for(const auto& entry:session.startup_entry)if(entry.find_first_of("\r\n")!=std::string::npos)throw std::runtime_error("Startup entry contains a line break");
    auto text="[Session]\nformat=1\nlaneA="+session.Id(0)+"\nlaneB="+session.Id(1)
        +"\nstartupEntryA="+session.startup_entry[0]+"\nstartupEntryB="+session.startup_entry[1]+"\nsynchronousStartup="+(session.synchronous_startup?"1":"0")+"\n";
    if(std::filesystem::exists(path)) {
        std::string previous;
        if(!twinmeleon::read_preset_text(path.c_str(),previous))throw std::runtime_error("Session configuration cannot be read before saving");
        auto config=twinmeleon::installation::ini::parse(previous);
        auto& own=config.sections["Session"];
        for(auto& [name,value]:FieldsText(text,"Session"))own[name]=std::move(value);
        own.erase("workspace");
        own.erase("ngxReplayA");own.erase("ngxReplayB");
        text="[Session]\n";
        for(const auto& [name,value]:own)text+=name+'='+value+'\n';
        const auto [begin,end]=SectionRange(previous,"Session");
        text=begin==previous.npos?previous+'\n'+text:previous.substr(0,begin)+text+previous.substr(end);
    }
    // Replace our own section only. Preserve unrelated configuration and the
    // last complete file if writing fails.
    const auto temporary=std::filesystem::path(path.native()+L"."+std::to_wstring(GetCurrentProcessId())+L".tmp");
    std::ofstream output(temporary,std::ios::binary|std::ios::trunc);
    output.write(text.data(),static_cast<std::streamsize>(text.size())); output.close();
    if(!output) throw std::runtime_error("Cannot save Twinmeleon settings: "+input_probe::Utf8(path.native()));
    if(!MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) throw std::runtime_error("Cannot replace Twinmeleon settings: "+input_probe::Utf8(path.native())+", win32="+std::to_string(GetLastError()));
}
inline void SaveSelection(const std::filesystem::path& path,const Session& selection,std::optional<Session>& saved) {
    Save(path,selection);
    // Publish the next-load choice only after the complete file was committed.
    saved=selection;
}
inline void ReadSession(const std::filesystem::path& path,Session& result,const LaneConfigurationFailure& report={}) {
    auto fields=Fields(path,"Session",true);result={};
    const auto product=twinmeleon::installation::installed_product::read(path.parent_path());
    result.workspace=product.workspace;
    if(result.workspace.empty())throw std::runtime_error("Twinmeleon workspace is not configured in "+input_probe::Utf8(product.settings.native()));
    const char* keys[]{"laneA","laneB"};
    for(unsigned slot=0;slot<2;++slot)if(!fields[keys[slot]].empty()) {
        SessionLane lane;lane.id=lane.label=fields[keys[slot]];lane.slot=slot;result.lanes.push_back(std::move(lane));
    }
    result.startup_entry={fields["startupEntryA"],fields["startupEntryB"]};
    const auto synchronous=fields["synchronousStartup"];
    if(!synchronous.empty() && synchronous!="0" && synchronous!="1")throw std::runtime_error("synchronousStartup requires 0 or 1");
    result.synchronous_startup=synchronous=="1";
    const auto runtime=product.managed?product.runtime:twinmeleon::installation::runtime_root();
    const char* legacy_keys[]{"ngxReplayA","ngxReplayB"};
    for(auto& lane:result.lanes) {
        const auto legacy=fields.find(legacy_keys[lane.slot]);
        LoadSessionLane(lane,result,runtime,report,legacy==fields.end()?std::nullopt:std::optional<std::string_view>(legacy->second));
    }
}
inline Session ReadSession(const std::filesystem::path& path) {
    Session result;ReadSession(path,result);
    return result;
}
}
