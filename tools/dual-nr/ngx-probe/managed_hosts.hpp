#pragma once
#include "host_source.hpp"
#include "environment.hpp"
#include "environment_files.hpp"
#include "environment_usage.hpp"
#include "managed_host_image.hpp"
#include "managed_process_stop.hpp"

namespace ngx_managed {
inline ngx_environment::Session selection;
inline std::filesystem::path log_directory;
inline bool normal_logging=false;
inline void ConfigureInputs() {
    auto& entries=selection.lanes;
    ngx_source::staged_transport=normal_logging || std::any_of(entries.begin(),entries.end(),[](const auto& lane){return lane.JointInput();})
        || (!entries.empty() && std::any_of(entries.begin(),entries.end(),[&](const auto& lane){return lane.LateInput()!=entries.front().LateInput();}));
    ngx_source::late_input=!entries.empty() && std::all_of(entries.begin(),entries.end(),[](const auto& lane){return lane.LateInput();});
    ngx_source::input_contracts={ngx_host::LaneInputContract{0,false},ngx_host::LaneInputContract{0,false}};
    const bool runnable=std::any_of(entries.begin(),entries.end(),[](const auto& entry){return entry.entry_error.empty();});
    if(normal_logging){ngx_source::lane_count=runnable?2u:0u;ngx_source::lane_slots={0,1};}
    for(unsigned index=0;index<entries.size();++index) {
        if(!entries[index].entry_error.empty())continue;
        const auto i=normal_logging?entries[index].slot:index;
        ngx_source::input_contracts[i]=entries[index].JointInput()?ngx_host::LaneInputContract::Combined()
            :entries[index].LateInput()?ngx_host::LaneInputContract::Effects(ngx_source::staged_transport):ngx_host::LaneInputContract::Ngx();
        ngx_source::input_contracts[i].replay_ngx=selection.replay[entries[index].slot]!=ngx_replay::Policy::never;
    }
    ngx_source::enabled=std::any_of(entries.begin(),entries.end(),[](const auto& lane){return lane.entry_error.empty() && !lane.LateInput();});
    for(unsigned i=0;i<ngx_source::lane_count;++i) {
        const auto& contract=ngx_source::input_contracts[i];
        continuation::report("lane_input_contract",",\"lane\":"+std::to_string(i)+",\"stages\":"+std::to_string(contract.stages)+",\"split_scene\":"+(contract.split_scene?"true":"false"));
    }
}
// Windows CommandLineToArgvW/CRT quoting, including a trailing backslash.
inline std::wstring Quote(const std::wstring& value) {
    std::wstring result=L"\""; size_t slashes=0;
    for(const auto c:value) {
        if(c==L'\\') { ++slashes; continue; }
        result.append(c==L'"'?slashes*2+1:slashes,L'\\'); slashes=0; result+=c;
    }
    result.append(slashes*2,L'\\'); return result+L'"';
}
inline void StartEntry(ngx_source::Session& source,unsigned i,const ngx_environment::Environment& entry,const std::filesystem::path& workspace,const std::filesystem::path& logs,ngx_replay::Policy replay=ngx_replay::Policy::automatic) {
    ngx_environment::usage::Check(entry);
    if(normal_logging && entry.automatic_startup) {
        const auto prepared=ngx_environment::files::PrepareForCurrentGame(workspace,entry.id);
        if(prepared.action!=ngx_environment::dependencies::Action::unchanged) {
            std::ostringstream fields;fields<<",\"lane\":"<<i<<",\"environment\":"<<std::quoted(entry.id)<<",\"action\":"<<std::quoted(prepared.action==ngx_environment::dependencies::Action::library_copied?"game_dlss_copied":"placeholder_removed")<<",\"source\":"<<std::quoted(input_probe::Utf8(prepared.source.native()))<<",\"version\":"<<std::quoted(prepared.version);
            continuation::report("environment_dependency_prepared",fields.str());
        }
    }
    const auto image=entry.automatic_startup?PrepareHostImage(entry.helper,entry.working_directory):entry.helper;
    if(entry.automatic_startup) {
        std::ostringstream identity;identity<<",\"lane\":"<<i<<",\"source\":"<<std::quoted(input_probe::Utf8(entry.helper.native()))<<",\"image\":"<<std::quoted(input_probe::Utf8(image.native()));
        continuation::report("managed_host_image",identity.str());
    }
    const auto directory=!normal_logging && ngx_host::transport_generation?logs/(L"generation-"+std::to_wstring(ngx_host::transport_generation)):logs;
    if(!normal_logging)std::filesystem::create_directories(directory);
        // Record identity before CreateProcess so even a loader failure has a
        // user A/B slot and complete environment paths. Metadata is declarative.
        std::ostringstream context;
        context<<",\"lane\":"<<i<<",\"slot\":"<<i<<",\"generation\":"<<source.shared->generation<<",\"epoch\":"<<source.shared->lanes[i].epoch<<",\"log_directory\":"<<std::quoted(input_probe::Utf8(directory.native()))<<",\"environment\":";
        ngx_environment::Print(entry,context);
        continuation::report("managed_host_starting",context.str());
        std::wstring command=Quote(image.native())+L" "+std::to_wstring(source.shared->producer_pid)+L" "+std::to_wstring(i);
        command+=entry.EffectsApi()?L" --effects ":entry.DriverApi()?L" --ngx-native ":L" --ngx "; command+=Quote(entry.device_proxy.native());
        if(!entry.bootstrap_entry.empty())command+=L" --bootstrap-entry "+Quote(entry.bootstrap_entry.native());
        if(!entry.entry_alias_source.empty())command+=L" --entry-alias-source "+Quote(entry.entry_alias_source.native());
        if(entry.automatic_startup)command+=L" --package-directory "+Quote(entry.package_directory.native());
        if(entry.automatic_startup && entry.EffectsApi() && entry.JointInput()) {
            // Activate only for actual early source calls. No per-package route
            // declaration or plugin-private setting is needed.
            const auto map=entry.driver_map.empty()?workspace/L"compatibility"/L"driver-info.bin":entry.driver_map;
            command+=L" --source-ngx-caller "+Quote(map.native());
        }
        if(entry.DriverApi()) command+=L" "+Quote(entry.api_runtime.native())+L" --ngx-search-path "+Quote(entry.package_directory.native())+L" --driver-map "+Quote(entry.driver_map.native());
        else if(!entry.EffectsApi()) {
            if(!entry.api_runtime.empty())command+=L" --api-runtime "+Quote(entry.api_runtime.native());
            command+=L" --driver-map "+Quote(entry.driver_map.native());
        }
        if(!entry.reshade_base.empty()) command+=L" --reshade-base "+Quote(entry.reshade_base.native());
        command+=L" --generation "+std::to_wstring(source.shared->generation);
        command+=L" --ngx-replay "+ngx_environment::Wide(ngx_replay::Name(replay));
        command+=entry.compatibility.native_object_query?L" --native-object-query 1":L" --native-object-query 0";
        command+=entry.reshade_ui?L" --reshade-ui 1":L" --reshade-ui 0";
        if(normal_logging)command+=L" --log-directory "+Quote(directory.native())+L" --log-slot "+std::to_wstring(i);
        const auto prefix=i?L"host-b":L"host";
        SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES),nullptr,TRUE};
        HANDLE output=CreateFileW(normal_logging?L"NUL":(directory/(std::wstring(prefix)+L".stdout.jsonl")).c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&security,normal_logging?OPEN_EXISTING:CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        HANDLE error=CreateFileW(normal_logging?L"NUL":(directory/(std::wstring(prefix)+L".stderr.txt")).c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&security,normal_logging?OPEN_EXISTING:CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(output==INVALID_HANDLE_VALUE || error==INVALID_HANDLE_VALUE) { const auto code=GetLastError(); if(output!=INVALID_HANDLE_VALUE) CloseHandle(output); if(error!=INVALID_HANDLE_VALUE) CloseHandle(error); throw std::runtime_error("Managed host log create win32="+std::to_string(code)); }
        // Inherit only the two log streams, never arbitrary game handles.
        SIZE_T bytes=0; InitializeProcThreadAttributeList(nullptr,1,0,&bytes);
        std::vector<unsigned char> storage(bytes);
        auto attributes=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if(!InitializeProcThreadAttributeList(attributes,1,0,&bytes)) { const auto code=GetLastError(); CloseHandle(output); CloseHandle(error); throw std::runtime_error("Managed host attributes win32="+std::to_string(code)); }
        HANDLE handles[]={output,error};
        const bool configured=UpdateProcThreadAttribute(attributes,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,handles,sizeof(handles),nullptr,nullptr)!=FALSE;
        STARTUPINFOEXW startup{}; startup.StartupInfo.cb=sizeof(startup); startup.StartupInfo.dwFlags=STARTF_USESTDHANDLES|STARTF_USESHOWWINDOW;
        startup.StartupInfo.hStdOutput=output; startup.StartupInfo.hStdError=error; startup.StartupInfo.wShowWindow=SW_HIDE; startup.lpAttributeList=attributes;
        PROCESS_INFORMATION process{}; Sleep(500);
        const bool created=configured && CreateProcessW(image.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,nullptr,entry.working_directory.c_str(),&startup.StartupInfo,&process)!=FALSE;
        const auto code=GetLastError(); DeleteProcThreadAttributeList(attributes); CloseHandle(output); CloseHandle(error);
        if(!created) throw std::runtime_error("Managed host start lane "+std::to_string(i)+" win32="+std::to_string(code));
        CloseHandle(process.hThread); source.lanes[i].process=process.hProcess;
        std::ostringstream fields; fields<<",\"lane\":"<<i<<",\"slot\":"<<i<<",\"pid\":"<<process.dwProcessId<<",\"id\":"<<std::quoted(entry.id)<<",\"api_interface\":"<<std::quoted(entry.api_interface)<<",\"generation\":"<<source.shared->generation<<",\"epoch\":"<<source.shared->lanes[i].epoch<<",\"log_directory\":"<<std::quoted(input_probe::Utf8(directory.native()))<<",\"helper\":"<<std::quoted(input_probe::Utf8(entry.helper.native()));
        continuation::report("managed_host_started",fields.str());
}
inline std::function<void(ngx_source::Session&,unsigned)> Starter(unsigned index) {
    const auto selected=normal_logging?selection.Index(index):static_cast<int>(index);
    if(selected<0 || static_cast<size_t>(selected)>=selection.lanes.size())throw std::logic_error("Host starter requires a selected lane");
    return [entry=ngx_environment::Environment(selection.lanes[selected]),workspace=selection.workspace,logs=log_directory,replay=selection.replay[selection.lanes[selected].slot]](ngx_source::Session& source,unsigned lane) {StartEntry(source,lane,entry,workspace,logs,replay);};
}
inline void StartLane(ngx_source::Session& source,unsigned index) {Starter(index)(source,index);}
inline void Start(ngx_source::Session& source) {
    for(unsigned index=0;index<selection.lanes.size();++index) {
        const auto lane=normal_logging?selection.lanes[index].slot:index;
        if(!source.shared->lanes[lane].input.stages)continue;
        try{StartLane(source,lane);}
        catch(const std::runtime_error& error){
            if(!normal_logging || FAILED(source.device->GetDeviceRemovedReason()))throw;
            strncpy_s(source.shared->lanes[lane].error,error.what(),_TRUNCATE);source.shared->lanes[lane].failed=1;
        }
    }
}
inline void StopLane(ngx_source::Session& source,unsigned i) {
    if(source.lanes[i].process) {
        const auto started=GetTickCount64();
        const auto identity=",\"lane\":"+std::to_string(i)+",\"generation\":"+std::to_string(source.shared->generation)+",\"epoch\":"+std::to_string(source.shared->lanes[i].epoch)+",\"pid\":"+std::to_string(source.shared->lanes[i].host_pid);
        twmn_gpu_shutdown::Emit("{\"event\":\"managed_host_stop_begin\""+identity+",\"tick_ms\":"+std::to_string(started)+"}");
        const auto result=StopProcess(source.lanes[i].process);
        const std::string fields=",\"lane\":"+std::to_string(i)+",\"generation\":"+std::to_string(source.shared->generation)+",\"epoch\":"+std::to_string(source.shared->lanes[i].epoch)+",\"pid\":"+std::to_string(source.shared->lanes[i].host_pid)
            +",\"wait\":"+std::to_string(result.initial_wait)+",\"final_wait\":"+std::to_string(result.final_wait)+",\"wait_timed_out\":"+(result.initial_wait==WAIT_TIMEOUT?"true":"false")
            +",\"termination_attempted\":"+(result.termination_attempted?"true":"false")+",\"termination_win32\":"+std::to_string(result.termination_error)
            +",\"elapsed_ms\":"+std::to_string(GetTickCount64()-started)+",\"exit_code\":"+std::to_string(result.exit_code)+",\"forced\":"+(result.forced?"true":"false");
        twmn_gpu_shutdown::Emit("{\"event\":\"managed_host_stop_result\""+fields+",\"operation\":"+twmn_gpu_shutdown::Quote(result.failure?result.failure:"completed")+",\"win32\":"+std::to_string(result.error)+"}",result.failure||result.forced||result.exit_code!=0);
        if(result.failure) {
            continuation::report("observer_error",fields+",\"operation\":\""+result.failure+"\",\"win32\":"+std::to_string(result.error));
            throw std::runtime_error(std::string(result.failure)+" win32="+std::to_string(result.error)+" termination_win32="+std::to_string(result.termination_error));
        }
        continuation::report("managed_host_stopped",fields);
        // The stopped epoch's error was recorded above; it cannot fail its replacement.
        CloseHandle(source.lanes[i].process);source.lanes[i].process=nullptr;
    }
}
inline void Stop(ngx_source::Session& source) {
    for(unsigned i=0;i<source.shared->lane_count;++i)StopLane(source,i);
}
}
