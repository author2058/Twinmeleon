#include "host_contract.hpp"
#include "host_ngx_api.hpp"
#include "host_feature_dimensions.hpp"
#include "host_feature_lifetimes.hpp"
#include "host_resource_bank.hpp"
#include "host_runtime_surface.hpp"
#include "public_runtime_backend.hpp"
#include "pixel_pair_diagnostic.hpp"
#include "replay_failure.hpp"
#include "../diagnostic_logging.hpp"
#include "resource_transport.hpp"
#include "../input-probe/native_ui_process_input.hpp"
#include "../input-probe/native_ui_host_input.hpp"
#include "../input-probe/native_ui_transport.hpp"
#include "../input-probe/host_environment.hpp"
#include "environment.hpp"
#include "package_inspection.hpp"
#include "entry_loading.hpp"
#include "runtime_observation.hpp"
#include "host_native_identity.hpp"
#include "driver_mapping.hpp"
#include "driver_shutdown_adapter.hpp"
#include "driver_object_boundary.hpp"
#include "host_graphics_identity.hpp"
#include "directml_host_interop.hpp"
#include "present_scene.hpp"
#include "host_d3d11_menu.hpp"
#include "gpu_cost_probe.hpp"
#include "startup_cpu_snapshot.hpp"
#include "startup_thread_priority.hpp"
#include "observation_readback_diagnostics.hpp"
#include <iostream>
#include <iomanip>
#include <memory>
#include <optional>
#include <set>
#include <io.h>
#include <fcntl.h>

using namespace ngx_host;
struct HostFeatureState {
    FeatureDimensions dimensions;
    unsigned long long creation_id=0,feature_id=0,evaluation_id=0,evaluation_resets=0;
    ngx_abi::Parameters* parameters=nullptr,*evaluation_parameters=nullptr;
    ngx_abi::Handle* feature=nullptr;
    ComPtr<ID3D12Resource> scratch;
    ComPtr<ID3D11Buffer> scratch11;
    ngx_replay::RejectedCreation rejected;
    bool reuse_reported=false;
};
UINT64 ui_deadline=0;
DWORD UiRemaining() { return Remaining(ui_deadline); }
thread_local ID3D12GraphicsCommandList* captured_native_list=nullptr;
void CaptureNativeList(reshade::api::command_list* command) {
    if(command->get_device()->get_api()!=reshade::api::device_api::d3d12)return;
    captured_native_list=reinterpret_cast<ID3D12GraphicsCommandList*>(command->get_native());
}
void ReportStartupPriority(const char* phase,const char* operation,int previous,int selected,DWORD error) noexcept {
    std::ostringstream row;
    row<<"{\"event\":\"host_startup_priority\",\"phase\":"<<std::quoted(phase)<<",\"operation\":"<<std::quoted(operation)
       <<",\"thread\":"<<GetCurrentThreadId()<<",\"previous\":"<<previous<<",\"selected\":"<<selected<<",\"win32\":"<<error<<",\"tick_ms\":"<<GetTickCount64()<<'}';
    twmn_gpu_shutdown::Emit(row.str(),error!=0);
}
int wmain(int argc,wchar_t** argv) {
    twmn_diagnostics::Initialize();
    twinmeleon::logging::CaptureConsole logs;
    Shared* shared=nullptr; Shared* wire=nullptr; HANDLE mapping=nullptr,failed_event=nullptr,lane_failed_event=nullptr; unsigned lane=0;
    const char* stage="arguments"; unsigned diagnostic_sequence=0;
    auto begin=[&](const char* value) {
        stage=value;
        ngx_observation::Context(value,diagnostic_sequence);
        // Flush before entering external code: a crash or hang may never return.
        static std::set<std::string> reported_stages;
        twmn_diagnostics::ReportStop(std::cout);
        const bool first_stage=reported_stages.insert(value).second;
        if(twmn_diagnostics::Detailed() || first_stage)
        {
            std::ostringstream row;row<<"{\"event\":\"host_stage\",\"stage\":"<<std::quoted(stage)<<",\"begin\":true,\"lane\":"<<lane<<",\"generation\":"<<transport_generation<<",\"sequence\":"<<diagnostic_sequence<<",\"tick_ms\":"<<GetTickCount64();
            if(first_stage)row<<ngx_startup_diagnostics::CpuFields();
            row<<'}';
            if(first_stage)twmn_gpu_shutdown::Emit(row.str());
            else twmn_diagnostics::Record(std::cout,true)<<row.str()<<std::endl;
        }
    };
    try {
        // Declared before the host's owning objects, so this runs after their
        // destructors. Process exit (CRT/DLL detach) is observed by the parent.
        struct ShutdownObjects {
            bool started=false;
            ID3D12CommandQueue* queue=nullptr;
            std::optional<twmn_gpu_shutdown::Window> window;
            ~ShutdownObjects() {
                if(queue)twmn_gpu_shutdown::Forget(queue);
                if(started){twmn_gpu_shutdown::Checkpoint("host","owned_objects_destroyed",nullptr);
                    twmn_gpu_shutdown::Emit("{\"event\":\"host_shutdown_objects_destroyed\",\"unwinding\":"+std::string(std::uncaught_exceptions()?"true":"false")+",\"tick_ms\":"+std::to_string(GetTickCount64())+"}");}
            }
        } shutdown_objects;
        bool managed_logging=false;
        for(int i=1;i<argc;++i)if(wcscmp(argv[i],L"--log-directory")==0)managed_logging=true;
        if(!managed_logging && (_setmode(_fileno(stdout),_O_BINARY)<0 || _setmode(_fileno(stderr),_O_BINARY)<0))
            throw std::runtime_error("Host log binary newline mode failed");
        if(argc>3 && wcscmp(argv[1],L"--installation-root")==0) {
            twinmeleon::installation::public_root_override=std::filesystem::absolute(argv[2]);argv+=2;argc-=2;
        }
        if(argc>1 && std::wstring_view(argv[1]).starts_with(L"--"))
            twinmeleon::installation::execution_runtime_override=twinmeleon::installation::module_directory(nullptr).parent_path();
        if(argc==3 && wcscmp(argv[1],L"--inspect-package")==0) {
            const auto root=std::filesystem::absolute(argv[2]);
            ngx_package::Print(root,ngx_package::Inspect(root));std::cout<<std::endl;return 0;
        }
        if(argc==3 && wcscmp(argv[1],L"--pack-driver-map")==0) {
            if(_setmode(_fileno(stdin),_O_BINARY)<0) throw std::runtime_error("Driver mapping stdin binary mode failed");
            const std::string text{std::istreambuf_iterator<char>(std::cin),std::istreambuf_iterator<char>()};
            if(std::cin.bad()) throw std::runtime_error("Driver mapping stdin read failed");
            ngx_driver::Pack(text,argv[2]);
            std::cout<<"{\"packed\":true,\"encrypted\":true,\"pluginExecution\":false}"<<std::endl; return 0;
        }
        if(argc==4 && wcscmp(argv[1],L"--driver-map-info")==0) {
            ngx_driver::Print(ngx_driver::Select(std::filesystem::path(argv[2]),std::filesystem::path(argv[3]))); return 0;
        }
        if((argc==6 || argc==8) && wcscmp(argv[1],L"--save-session")==0) {
            if(twinmeleon::installation::installed_product::read(std::filesystem::path(argv[2]).parent_path()).workspace!=std::filesystem::absolute(argv[3]))
                throw std::runtime_error("Session workspace must match the shared installation settings");
            auto selected=ngx_environment::Select(argv[3],input_probe::Utf8(argv[4]),input_probe::Utf8(argv[5]));
            if(argc==8) {
                for(auto& entry:selected.lanes) {
                    auto settings=entry.compatibility;settings.replay=ngx_replay::Parse(input_probe::Utf8(argv[6+entry.slot]));
                    ngx_environment::SaveCompatibility(selected.workspace/L"environments"/ngx_environment::Wide(entry.id)/L"environment.ini",settings);
                }
                selected=ngx_environment::Select(argv[3],input_probe::Utf8(argv[4]),input_probe::Utf8(argv[5]));
            }
            ngx_environment::Save(argv[2],selected);
            std::cout<<"{\"saved\":true,\"pluginExecution\":false}"<<std::endl; return 0;
        }
        if(argc==4 && wcscmp(argv[1],L"--environment-info")==0) {
            ngx_environment::Print(ngx_environment::Read(argv[2],input_probe::Utf8(argv[3]))); std::cout<<std::endl; return 0;
        }
        if(argc==3 && wcscmp(argv[1],L"--list-environments")==0) {
            std::cout<<'['; bool first=true;
            for(const auto& entry:ngx_environment::List(argv[2])) {
                if(!first) std::cout<<','; first=false;
                ngx_environment::Print(entry);
            }
            std::cout<<']'<<std::endl; return 0;
        }
        if(argc==3 && wcscmp(argv[1],L"--session-info")==0) {
            const auto session=ngx_environment::ReadSession(argv[2]); std::cout<<"{\"workspace\":"<<std::quoted(input_probe::Utf8(session.workspace.native()))<<",\"lanes\":[";
            for(size_t i=0;i<session.lanes.size();++i) { if(i) std::cout<<','; ngx_environment::Print(session.lanes[i]); }
            std::cout<<"],\"laneA\":"<<std::quoted(session.Id(0))<<",\"laneB\":"<<std::quoted(session.Id(1))<<",\"ngxReplayA\":"<<std::quoted(ngx_replay::Name(session.replay[0]))<<",\"ngxReplayB\":"<<std::quoted(ngx_replay::Name(session.replay[1]))<<",\"startupEntryA\":"<<std::quoted(session.startup_entry[0])<<",\"startupEntryB\":"<<std::quoted(session.startup_entry[1])<<"}"<<std::endl; return 0;
        }
        if(argc<4) throw std::runtime_error("Usage: host_receiver source-pid lane --copy | --effects absolute-device-proxy [--source-ngx-caller absolute-encrypted-map] | --ngx absolute-provider-path [--api-runtime absolute-api-runtime] | --ngx-native absolute-device-proxy absolute-api-runtime --driver-map absolute-encrypted-map [--reshade-base absolute-config-directory] [--ngx-search-path absolute-package-directory]");
        const auto pid=static_cast<unsigned>(std::stoul(argv[1])); lane=static_cast<unsigned>(std::stoul(argv[2]));
        std::filesystem::path log_directory;unsigned log_slot=lane;
        for(int i=4;i+1<argc;++i){if(wcscmp(argv[i],L"--log-directory")==0)log_directory=argv[i+1];else if(wcscmp(argv[i],L"--log-slot")==0)log_slot=static_cast<unsigned>(std::stoul(argv[i+1]));}
        if(!log_directory.empty()){twinmeleon::logging::Configure(log_directory,log_slot?"host-b":"host-a",pid);logs.Start();}
        if(const auto error=twmn_diagnostics::JoinBudget(pid); error)
            std::cout<<"{\"event\":\"trace_setup_failed\",\"win32\":"<<error<<",\"detailed_trace\":false}"<<std::endl;
        std::cout<<"{\"event\":\"host_diagnostics\",\"detailed_trace\":"<<(twmn_diagnostics::Detailed()?"true":"false")<<",\"record_limit\":"<<twmn_diagnostics::record_limit<<",\"byte_limit\":"<<twmn_diagnostics::byte_limit<<",\"tick_ms\":"<<GetTickCount64()<<"}"<<std::endl;
        bool native_ngx=wcscmp(argv[3],L"--ngx-native")==0;
        bool use_ngx=native_ngx || wcscmp(argv[3],L"--ngx")==0;
        const bool effects_only=wcscmp(argv[3],L"--effects")==0;
        bool source_ngx_caller=false;
        auto replay_policy=ngx_replay::Policy::automatic;
        bool native_object_query=true;
        bool reshade_ui=true;
        const bool proxy_runtime=use_ngx || effects_only;
        const int provider_argc=native_ngx?6:5;
        bool selected_reshade_base=false;
        if(lane>=2 || (proxy_runtime && (argc<provider_argc || (argc-provider_argc)%2)) || (!proxy_runtime && ((argc-4)%2 || wcscmp(argv[3],L"--copy")!=0))) throw std::runtime_error("Invalid NGX host arguments");
        std::wstring ngx_search_path,driver_map_path,source_driver_map_path,shutdown_adapter_path,bootstrap_entry_path,entry_alias_source,package_directory,api_runtime_path=native_ngx?argv[5]:L"";
        for(int i=proxy_runtime?provider_argc:4;i<argc;i+=2) {
            if(wcscmp(argv[i],L"--reshade-base")==0) {
                selected_reshade_base=true;
                if(!SetEnvironmentVariableW(L"RESHADE_BASE_PATH_OVERRIDE",argv[i+1])) throw std::runtime_error("NGX host ReShade base selection failed");
            } else if(wcscmp(argv[i],L"--generation")==0) transport_generation=static_cast<unsigned>(std::stoul(argv[i+1]));
            else if(wcscmp(argv[i],L"--log-directory")==0 || wcscmp(argv[i],L"--log-slot")==0) {}
            else if(native_ngx && wcscmp(argv[i],L"--ngx-search-path")==0) ngx_search_path=argv[i+1];
            else if(effects_only && wcscmp(argv[i],L"--driver-shutdown-adapter")==0) shutdown_adapter_path=argv[i+1];
            else if(proxy_runtime && wcscmp(argv[i],L"--driver-map")==0) driver_map_path=argv[i+1];
            else if(effects_only && wcscmp(argv[i],L"--source-ngx-caller")==0) {source_ngx_caller=true;source_driver_map_path=argv[i+1];}
            else if(use_ngx && !native_ngx && wcscmp(argv[i],L"--api-runtime")==0) api_runtime_path=argv[i+1];
            else if(wcscmp(argv[i],L"--bootstrap-entry")==0) bootstrap_entry_path=argv[i+1];
            else if(wcscmp(argv[i],L"--entry-alias-source")==0) entry_alias_source=argv[i+1];
            else if(wcscmp(argv[i],L"--package-directory")==0) package_directory=argv[i+1];
            else if(wcscmp(argv[i],L"--ngx-replay")==0) replay_policy=ngx_replay::Parse(input_probe::Utf8(argv[i+1]));
            else if(wcscmp(argv[i],L"--native-object-query")==0) {
                const std::wstring_view value=argv[i+1];
                if(value!=L"0" && value!=L"1")throw std::runtime_error("--native-object-query requires 0 or 1");
                native_object_query=value==L"1";
            }
            else if(wcscmp(argv[i],L"--reshade-ui")==0) {
                const std::wstring_view value=argv[i+1];
                if(value!=L"0" && value!=L"1")throw std::runtime_error("--reshade-ui requires 0 or 1");
                reshade_ui=value==L"1";
            }
            else throw std::runtime_error("Unknown NGX host option");
        }
        input_probe::ui_builtin_overlay_enabled=reshade_ui;
        twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)<<"{\"event\":\"host_reshade_ui_policy\",\"lane\":"<<lane<<",\"builtin_ui\":"<<(reshade_ui?"true":"false")<<",\"selected_before_plugin_load\":true}"<<std::endl;
        if(native_ngx && (driver_map_path.empty() || !std::filesystem::path(driver_map_path).is_absolute())) throw std::runtime_error("Native NGX requires an absolute encrypted driver mapping path");
        if(effects_only && (!shutdown_adapter_path.empty() || !driver_map_path.empty()) && (shutdown_adapter_path.empty() || driver_map_path.empty() || !std::filesystem::path(shutdown_adapter_path).is_absolute() || !std::filesystem::path(driver_map_path).is_absolute())) throw std::runtime_error("Driver shutdown adapter requires absolute runtime and mapping paths");
        if(!api_runtime_path.empty() && !std::filesystem::path(api_runtime_path).is_absolute()) throw std::runtime_error("NGX API runtime path must be absolute");
        if(source_ngx_caller && !std::filesystem::path(source_driver_map_path).is_absolute())throw std::runtime_error("Automatic source NGX caller requires an absolute driver mapping path");
        if(use_ngx && !native_ngx && !driver_map_path.empty() && !std::filesystem::path(driver_map_path).is_absolute())throw std::runtime_error("NGX proxy driver mapping path must be absolute");
        mapping=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,Name(pid,L"metadata").c_str()); if(!mapping) throw std::runtime_error("NGX host metadata open failed");
        ngx_observation::replay_policy=replay_policy;
        twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)<<"{\"event\":\"host_replay_policy\",\"lane\":"<<lane<<",\"policy\":"<<std::quoted(ngx_replay::Name(replay_policy))<<",\"applied_before_plugin_load\":true}"<<std::endl;
        twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)<<"{\"event\":\"host_native_object_query_policy\",\"lane\":"<<lane<<",\"enabled\":"<<(native_object_query?"true":"false")<<",\"scope\":\"supplemental_host_list_query\",\"selected_before_plugin_load\":true}"<<std::endl;
        shared=static_cast<Shared*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Shared))); if(!shared || shared->version!=protocol || shared->producer_pid!=pid || lane>=shared->lane_count || shared->generation!=transport_generation) throw std::runtime_error("NGX host transport identity mismatch");
        const bool api11=shared->source_api==11;
        wire=shared;auto& slot=wire->lanes[lane];
        const auto epoch=slot.epoch;
        std::cout<<"{\"event\":\"host_lane_contract\",\"lane\":"<<lane<<",\"stages\":"<<slot.input.stages<<",\"split_scene\":"<<(slot.input.split_scene?"true":"false")<<",\"staged_transport\":"<<(shared->staged_transport?"true":"false")<<"}"<<std::endl;
        lane_failed_event=Event(pid,LaneSuffix(lane,L"failed",epoch).c_str(),false);
        failed_event=Event(pid,L"failed",false); auto input_event=Event(pid,LaneSuffix(lane,L"input",epoch).c_str(),false),output_event=Event(pid,LaneSuffix(lane,L"output",epoch).c_str(),false),closing_event=Event(pid,LaneSuffix(lane,L"closing",epoch).c_str(),false),ack_event=Event(pid,LaneSuffix(lane,L"ack",epoch).c_str(),false);
        auto registered=Event(pid,LaneSuffix(lane,L"registered",epoch).c_str(),false); slot.host_pid=GetCurrentProcessId(); if(!SetEvent(registered)) throw std::runtime_error("NGX host registration notification failed");
        Sleep(500); auto source_process=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid); if(!source_process) throw std::runtime_error("NGX host source process open failed");
        auto wait=[&](HANDLE requested) {
            const HANDLE events[]={failed_event,requested,closing_event,source_process}; const auto result=WaitForMultipleObjects(4,events,FALSE,Remaining(shared->deadline));
            if(result==WAIT_OBJECT_0 || wire->failed) throw std::runtime_error(std::string("NGX host failure lane ")+std::to_string(wire->failed-1)+": "+wire->lanes[wire->failed-1].error);
            if(result==WAIT_OBJECT_0+2) return false;
            if(result==WAIT_OBJECT_0+3) throw std::runtime_error("NGX source exited without a closing event");
            if(result!=WAIT_OBJECT_0+1) throw std::runtime_error("NGX host wait result="+std::to_string(result));
            return true;
        };
        begin("first_input_wait");
        if(!wait(input_event)) {
            // Applying another selection can retire a prepared host before
            // any real input arrives. No plugin or GPU runtime was loaded.
            std::cout<<"{\"event\":\"host_shutdown\",\"frames\":0,\"last_sequence\":0,\"generation\":"<<shared->generation<<",\"normal\":true,\"before_first_input\":true}"<<std::endl;
            for(auto handle:{input_event,output_event,closing_event,ack_event,registered,source_process,failed_event,lane_failed_event})CloseHandle(handle);
            UnmapViewOfFile(wire?wire:shared);CloseHandle(mapping);return 0;
        }
        ngx_startup_diagnostics::ThreadPriorityScope preparation_priority("runtime_prepare",&ReportStartupPriority);
        Shared input_view=*wire;
        auto refresh_input=[&] {static_cast<InputPacket&>(input_view)=slot.packet;if(ngx_cost::Enabled())twinmeleon::frame_timeline::SetContext(input_view.source_sequence,input_view.sequence,input_view.input_stage,static_cast<int>(lane));};
        refresh_input();shared=&input_view;
        ParameterBuffer parameter_buffer;
        FeatureStates<HostFeatureState> feature_states;
        auto& feature_state=feature_states.Active();
        auto& feature_dimensions=feature_state.dimensions;
        auto parameter_frame=parameter_buffer.Read(*shared);
        auto& creation_id=feature_state.creation_id;auto& feature_id=feature_state.feature_id;
        std::cout<<"{\"event\":\"host_input_contract\",\"source_pid\":"<<pid<<",\"lane\":"<<lane<<",\"generation\":"<<shared->generation<<",\"feature\":"<<static_cast<unsigned>(parameter_frame.feature)<<",\"feature_id\":"<<parameter_frame.feature_id<<",\"input_width\":"<<shared->input_width<<",\"input_height\":"<<shared->input_height<<",\"output_width\":"<<shared->output.Width<<",\"output_height\":"<<shared->output.Height<<",\"output_format\":"<<shared->output.Format<<",\"native_ui_requested\":"<<(shared->native_ui?"true":"false")<<",\"late_input\":"<<(!slot.input.Consumes(ngx_stage)?"true":"false")<<",\"joint_input\":"<<(slot.input.Joint()?"true":"false")<<",\"input_stage\":"<<shared->input_stage<<",\"depth_available\":"<<(shared->inputs[1].Dimension!=D3D12_RESOURCE_DIMENSION_UNKNOWN?"true":"false")<<",\"motion_available\":"<<(shared->inputs[2].Dimension!=D3D12_RESOURCE_DIMENSION_UNKNOWN?"true":"false")<<"}"<<std::endl;
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        if(proxy_runtime) {
            // Graphics dependencies can load the native entry before the
            // explicit module load. Publish host capabilities before that.
            input_probe::process_input::Install();
            fg_capabilities::Enable();
            ngx_observation::Begin();
            if(source_ngx_caller) {
                ngx_driver::objects::Configure(source_driver_map_path);
                ngx_observation::observe_driver_call=&ngx_observation::DriverRequest;
            } else if(use_ngx && !native_ngx && !driver_map_path.empty())ngx_driver::objects::ConfigureProxyObjects(driver_map_path);
        }
        HMODULE provider=nullptr,device_provider=nullptr,native_entry=nullptr;
        ngx_entry::Modules modules;
        std::optional<ngx_driver::Selection> driver_mapping;
        // Load the real graphics library before a renamed ReShade proxy: its
        // exported factory requires a hook trampoline to an existing DXGI module.
        // System32 selection prevents an executable-adjacent proxy from winning.
        const auto system_dxgi=LoadLibraryExW(L"dxgi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!system_dxgi) throw std::runtime_error("NGX host system DXGI load failed");
        std::unique_ptr<PublicRuntimeBackend> public_probe;
        bool public_live=false;
        if(api11 && !LoadLibraryExW(L"d3d11.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32))throw std::runtime_error("Host system D3D11 load failed");
        const auto prepare_source_api=[&] {
            if(const auto source_api=ngx_entry::PrepareObservedSourceApi(modules,source_ngx_caller && slot.input.Joint() && shared->input_stage==0,replay_policy,parameter_frame.source_api_runtime))
                ngx_observation::Ngx(source_api,true);
        };
        // Prepare private UI work before the explicit plugin load. Graphics
        // dependencies can already load a native entry here, so capabilities
        // and object conversion above must precede this device initialization.
        std::unique_ptr<input_probe::NativeUiTransport> ui;
        ComPtr<ID3D12Device> private_device;ComPtr<ID3D12CommandQueue> private_queue;
        if(shared->native_ui || api11 || proxy_runtime) {
            begin("private_ui_resources_prepare");
            using Factory=HRESULT(WINAPI*)(REFIID,void**);
            ComPtr<IDXGIFactory4> internal_factory;Check(Function<Factory>(system_dxgi,"CreateDXGIFactory1")(IID_PPV_ARGS(&internal_factory)),"Private UI factory");
            ComPtr<IDXGIAdapter> internal_adapter;Check(internal_factory->EnumAdapterByLuid(shared->adapter,IID_PPV_ARGS(&internal_adapter)),"Private UI adapter");
            ComPtr<ID3D12Device> internal_device;Check(D3D12CreateDevice(internal_adapter.Get(),D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&internal_device)),"Private UI device");
            if(proxy_runtime && !api11) {
                // Reuse the already-required raw UI device if public registration is rejected.
                public_probe=std::make_unique<PublicRuntimeBackend>();public_probe->Retain(internal_factory.Get(),internal_device.Get());ngx_public_events::enabled=true;
            }
            if(api11){private_device=internal_device;D3D12_COMMAND_QUEUE_DESC desc{};Check(private_device->CreateCommandQueue(&desc,IID_PPV_ARGS(&private_queue)),"Private transport queue");}
            if(shared->native_ui) {
                const auto& surface=api11?shared->output:RuntimePresentationSurface(shared->output,shared->presentation);
                ui=std::make_unique<input_probe::NativeUiTransport>();
                ui->PrepareObserver(internal_device.Get(),static_cast<unsigned>(surface.Width),surface.Height);
                twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)<<"{\"event\":\"host_ui_storage_prepared\",\"lane\":"<<lane<<",\"width\":"<<surface.Width<<",\"height\":"<<surface.Height<<",\"initial_input_width\":"<<shared->output.Width<<",\"initial_input_height\":"<<shared->output.Height<<",\"external_d3d11_surface\":"<<(api11?"true":"false")<<"}"<<std::endl;
            }
        }
        if(proxy_runtime) {
            if(!selected_reshade_base || !package_directory.empty())ngx_entry::PrepareOwnedRuntime(argv[4],package_directory);
            ngx_entry::PrepareAlias(bootstrap_entry_path,entry_alias_source);
            if(!bootstrap_entry_path.empty()) {begin("native_entry_load");native_entry=modules.Load(bootstrap_entry_path,"native-entry");}
            if(!shutdown_adapter_path.empty()) {
                begin("driver_shutdown_adapter_install");
                const auto driver=LoadLibraryW(shutdown_adapter_path.c_str());
                if(!driver) throw std::runtime_error("Driver shutdown adapter load win32="+std::to_string(GetLastError()));
                ngx_driver::shutdown_adapter::Install(driver,driver_map_path);
            }
            begin("device_provider_load");
            device_provider=modules.Load(argv[4],"graphics-device");
            ngx_observation::ReShade(device_provider);
            if(use_ngx) {
                begin("api_runtime_load");
                provider=modules.Load(api_runtime_path.empty()?argv[4]:api_runtime_path.c_str(),"algorithm-api");
                ngx_observation::Ngx(provider,native_ngx);
                begin("api_contract_selection");
                if(native_ngx) { driver_mapping=ngx_driver::Select(provider,driver_map_path); ngx_driver::Print(*driver_mapping); }
            }
            if(shared->native_ui || native_ngx || effects_only || slot.input.Joint()) {
                // Menu opening belongs to an explicit test fixture, not this loader.
                // Scene hosts preserve the runtime's effects policy. The
                // menu-only probe may disable effects on its transparent input.
                const auto attached=input_probe::TryAttachNativeUi(false,device_provider,false);
                if(!attached && public_probe && PublicRuntimeBackend::Available(device_provider)) {
                    public_live=true;begin("public_runtime_create");public_probe->Bootstrap(device_provider);public_probe->Prepare(*shared);public_probe->Run(device_provider);
                    // Let the public runtime install its loader interception before
                    // caching the API handle returned for the simulated game.
                    prepare_source_api();
                    input_probe::ui_module=device_provider;input_probe::ui_auto_open=false;input_probe::ui_menu_only=false;
                    input_probe::NativeRuntime(public_probe->Runtime());
                } else {
                    if(!attached && GetProcAddress(device_provider,"ReShadeRegisterAddon"))throw std::runtime_error("Selected ReShade runtime rejected host registration and provides no usable public effect-runtime interface");
                }
            }
            if(!public_live) {ngx_public_events::RestoreOriginals(ngx_observation::register_event_for_addon,ngx_observation::unregister_event_for_addon);public_probe.reset();}
            twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)<<"{\"event\":\"host_runtime_backend\",\"backend\":"<<std::quoted(public_live?"public_effect_runtime":"native_proxy")<<",\"host_addon_registered\":"<<(input_probe::ui_addon_registered?"true":"false")<<"}"<<std::endl;
            if(slot.input.Joint() && !input_probe::ui_addon_registered && !public_live)throw std::runtime_error("Joint input requires a ReShade scene device provider; the selected graphics module exposes no public ReShade add-on entry. Keep the plugin as its native entry/API module and select the owned ReShade runtime for graphics.");
        }
        // A ReShade proxy must own factory/device creation so its add-ons see
        // the actual runtime. API dispatch remains a separate public NGX module.
        using Factory=HRESULT(WINAPI*)(REFIID,void**);
        using EventFunction=void(*)(reshade::addon_event,void*);
        const auto register_event=proxy_runtime && !public_live?reinterpret_cast<EventFunction>(GetProcAddress(device_provider,"ReShadeRegisterEvent")):nullptr;
        const auto unregister_event=proxy_runtime && !public_live?reinterpret_cast<EventFunction>(GetProcAddress(device_provider,"ReShadeUnregisterEvent")):nullptr;
        if(register_event && unregister_event) {
            register_event(reshade::addon_event::init_device,reinterpret_cast<void*>(&ngx_output::InstallDevice));
            register_event(reshade::addon_event::init_command_list,reinterpret_cast<void*>(&ngx_output::InstallList));
            register_event(reshade::addon_event::init_command_queue,reinterpret_cast<void*>(&ngx_output::InstallQueue));
            register_event(reshade::addon_event::destroy_command_queue,reinterpret_cast<void*>(&ngx_output::ForgetQueue));
            if(ngx_readback_audit::Enabled()) {
                register_event(reshade::addon_event::copy_buffer_region,reinterpret_cast<void*>(&ngx_readback_audit::Copy));
                register_event(reshade::addon_event::map_buffer_region,reinterpret_cast<void*>(&ngx_readback_audit::Map));
                register_event(reshade::addon_event::destroy_resource,reinterpret_cast<void*>(&ngx_readback_audit::Destroy));
            }
        }
        // Native proxy consumers discover NGX during device initialization.
        if(!public_live)prepare_source_api();
        // Both proxy routes own factory creation, including swapchain/UI hooks.
        // Copy diagnostics use System32; NGX never bypasses the selected proxy.
        // A Windows proxy's exported creation entry is part of its native
        // installation contract. Merely loading it does not route factory calls.
        const auto factory_provider=native_entry && GetProcAddress(native_entry,"CreateDXGIFactory1")?native_entry:proxy_runtime?device_provider:system_dxgi;
        if(proxy_runtime)std::cout<<"{\"event\":\"host_graphics_factory\",\"native_entry_export\":"<<(factory_provider==native_entry?"true":"false")
                                 <<",\"module\":"<<reinterpret_cast<uintptr_t>(factory_provider)<<"}"<<std::endl;
        begin("graphics_device_create");
        const auto create_factory=Function<Factory>(factory_provider,"CreateDXGIFactory1");
        ComPtr<IDXGIFactory4> factory;if(public_live)factory=public_probe->Factory();else Check(create_factory(IID_PPV_ARGS(&factory)),"NGX host factory"); ComPtr<IDXGIAdapter> adapter; Check(factory->EnumAdapterByLuid(shared->adapter,IID_PPV_ARGS(&adapter)),"NGX host source adapter");
        DXGI_ADAPTER_DESC adapter_desc{}; const auto adapter_result=adapter->GetDesc(&adapter_desc);
        std::cout<<"{\"event\":\"host_adapter\",\"query_hresult\":"<<adapter_result<<",\"description\":"<<std::quoted(input_probe::Utf8(adapter_desc.Description))<<",\"vendor_id\":"<<adapter_desc.VendorId<<",\"device_id\":"<<adapter_desc.DeviceId<<",\"dedicated_video_bytes\":"<<adapter_desc.DedicatedVideoMemory<<",\"luid_low\":"<<shared->adapter.LowPart<<",\"luid_high\":"<<shared->adapter.HighPart<<"}"<<std::endl;
        ComPtr<ID3D12Device> device;
        using Device=HRESULT(WINAPI*)(IUnknown*,D3D_FEATURE_LEVEL,REFIID,void**);
        const auto create_device=proxy_runtime && !api11?Function<Device>(device_provider,"D3D12CreateDevice"):&D3D12CreateDevice;
        if(public_live)device=public_probe->Device();else if(api11)device=private_device;else Check(create_device(adapter.Get(),D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&device)),"NGX host device");
        D3D12_COMMAND_QUEUE_DESC queue_desc{}; ComPtr<ID3D12CommandQueue> queue; if(public_live)queue=public_probe->Queue();else if(api11)queue=private_queue;else Check(device->CreateCommandQueue(&queue_desc,IID_PPV_ARGS(&queue)),"NGX host queue");
        if(public_live){ngx_output::InstallNativeDevice(device.Get());ngx_output::InstallNativeQueue(queue.Get());ngx_output::InstallNativeList(reinterpret_cast<ID3D12GraphicsCommandList*>(input_probe::ui_runtime->get_command_queue()->get_immediate_command_list()->get_native()));}
        if(api11 || !register_event || !unregister_event){shutdown_objects.queue=queue.Get();twmn_gpu_shutdown::Observe(queue.Get());}
        std::unique_ptr<HostD3D11> d11;
        if(api11){d11=std::make_unique<HostD3D11>();d11->Init(adapter.Get(),proxy_runtime?device_provider:nullptr,device.Get(),queue.Get());}
        std::cout<<"{\"event\":\"host_graphics_api\",\"source_api\":"<<shared->source_api<<",\"plugin_api\":"<<(d11?11:12)<<",\"transport_api\":12}"<<std::endl;
        HWND runtime_window=nullptr; ComPtr<IDXGISwapChain1> runtime;
        if(proxy_runtime) {
            begin("runtime_swapchain_create");
            if(public_live){runtime_window=public_probe->Window();runtime=public_probe->Chain();}
            else {
            const auto desc=RuntimeSwapchainDescription(shared->output,shared->presentation,
                input_probe::ui_addon_registered && !(api11 && !slot.input.Joint() && slot.input.Consumes(ngx_stage)));
            runtime_window=CreateWindowExW(0,L"STATIC",L"Twinmeleon NGX host runtime",WS_POPUP,0,0,desc.Width,desc.Height,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr); if(!runtime_window) throw std::runtime_error("NGX host runtime window failed");
            std::cout<<"{\"event\":\"host_runtime_surface\",\"width\":"<<desc.Width<<",\"height\":"<<desc.Height<<",\"format\":"<<desc.Format
                <<",\"initial_input_format\":"<<shared->output.Format<<",\"game_presentation\":"<<(shared->presentation.Width?"true":"false")<<"}"<<std::endl;
            Check(factory->CreateSwapChainForHwnd(d11?static_cast<IUnknown*>(d11->device.Get()):static_cast<IUnknown*>(queue.Get()),runtime_window,&desc,nullptr,nullptr,&runtime),"NGX host runtime swapchain");
            }
            // Swapchain construction already initializes ReShade's runtime.
            // Present before NGX initialization lets add-ons process an empty
            // bootstrap frame and mutate their GPU state before feature creation.
        }
        if(proxy_runtime) input_probe::ReportHostEnvironment("runtime_created");
        begin("resource_transport_open");
        ComPtr<ID3D12Device> api_device=device;
        if(native_ngx && !api11) {
            if(!input_probe::ui_runtime) throw std::runtime_error("Native NGX requires the ReShade runtime device API");
            // Driver NGX consumes the native device, whereas our queue/UI work
            // must retain the ReShade proxy. Use the public API rather than
            // relying on a plugin to unwrap selected NGX calls for us.
            api_device=reinterpret_cast<ID3D12Device*>(input_probe::ui_runtime->get_device()->get_native());
            if(!api_device) throw std::runtime_error("ReShade returned no native NGX device");
            std::cout<<"{\"event\":\"host_device\",\"proxy\":"<<reinterpret_cast<uintptr_t>(device.Get())<<",\"ngx_native\":"<<reinterpret_cast<uintptr_t>(api_device.Get())<<"}"<<std::endl;
        }
        if(d11 && input_probe::ui_runtime) {
            auto* native=reinterpret_cast<ID3D11Device*>(input_probe::ui_runtime->get_device()->get_native());
            ComPtr<ID3D11DeviceContext> immediate;native->GetImmediateContext(&immediate);ngx_output::d3d11::InstallRuntimeModes(immediate.Get(),shared->native_ui);
            ngx_observation::proxy_device11=d11->device.Get();ngx_observation::native_device11=native;ngx_observation::proxy_context11=d11->context.Get();ngx_observation::native_context11=immediate.Get();
        }
        bool ui_initialized=false;
        HANDLE ui_request=nullptr,ui_ready=nullptr,ui_consumed=nullptr,present_request=nullptr,present_ready=nullptr;
        if(shared->native_ui) {
            auto& ui_slot=wire->ui.outputs[lane]; ui_slot.consumer_pid=GetCurrentProcessId();
            input_probe::AttachHostInput(wire->ui,lane,runtime_window,device_provider);
            ui_request=Event(pid,LaneSuffix(lane,L"ui-request",epoch).c_str(),false); ui_ready=Event(pid,LaneSuffix(lane,L"ui-ready",epoch).c_str(),false); ui_consumed=Event(pid,LaneSuffix(lane,L"ui-consumed",epoch).c_str(),false);
            present_request=Event(pid,LaneSuffix(lane,L"present-request",epoch).c_str(),false);present_ready=Event(pid,LaneSuffix(lane,L"present-ready",epoch).c_str(),false);
        }
        auto initialize_ui=[&]() {
            if(!shared->native_ui || ui_initialized)return;
            auto& ui_slot=wire->ui.outputs[lane];
            ui->Init(device.Get(),queue.Get(),runtime.Get(),pid,GetCurrentProcessId(),ui_slot,1,true,api11?&shared->output:nullptr); ui_slot.ui_desc=ui->Desc();ui_initialized=true;
        };
        if(!slot.input.Joint())initialize_ui();
        std::array<HostResourceBank,3> banks;
        std::array<ComPtr<ID3D12Resource>,3> inputs,private_inputs;
        ComPtr<ID3D12Resource> output;
        auto bind_resources=[&]() -> HostResourceBank& {
            const auto index=shared->staged_transport?shared->input_stage:0u;
            if(index>=banks.size())throw std::runtime_error("Unknown host input stage="+std::to_string(index));
            auto& bank=banks[index];
            const bool rebound=bank.output!=nullptr;
            if(bank.Bind(device.Get(),pid,lane,*shared,api11,[&](auto desc,bool share,auto state){return api11?d11->CreateTexture(desc):Texture(device.Get(),desc,share,state);})) {
                std::cout<<"{\"event\":\"host_resource_bank\",\"input_stage\":"<<index<<",\"resource_generation\":"<<bank.generation<<",\"rebound\":"<<(rebound?"true":"false")
                    <<",\"width\":"<<shared->output.Width<<",\"height\":"<<shared->output.Height<<",\"format\":"<<shared->output.Format<<",\"feature_id\":"<<feature_id<<",\"plugin_runtime_preserved\":true}"<<std::endl;
            }
            inputs=bank.inputs;private_inputs=bank.private_inputs;output=bank.output;
            return bank;
        };
        bind_resources();
        auto ready=Open<ID3D12Fence>(device.Get(),pid,LaneSuffix(lane,L"ready-fence",epoch).c_str()),consumed=Open<ID3D12Fence>(device.Get(),pid,LaneSuffix(lane,L"consumed-fence",epoch).c_str());
        ComPtr<ID3D12Fence> complete; Check(device->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&complete)),"NGX host completion fence"); const auto fence_handle=Share(device.Get(),complete.Get(),pid,LaneSuffix(lane,L"host-fence",epoch).c_str());
        ComPtr<ID3D12Fence> prepare_complete; Check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&prepare_complete)),"NGX host preparation fence");
        ComPtr<ID3D12CommandAllocator> allocator; ComPtr<ID3D12GraphicsCommandList> list; Check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)),"NGX host allocator");
        captured_native_list=nullptr;
        if(register_event && unregister_event) register_event(reshade::addon_event::init_command_list,reinterpret_cast<void*>(&CaptureNativeList));
        const auto list_result=device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list));
        if(register_event && unregister_event) unregister_event(reshade::addon_event::init_command_list,reinterpret_cast<void*>(&CaptureNativeList));
        Check(list_result,"NGX host list");
        if(public_live){captured_native_list=list.Get();ngx_output::InstallNativeList(list.Get());}
        ComPtr<ID3D12CommandAllocator> interop_allocator;ComPtr<ID3D12GraphicsCommandList> interop_list;
        if(api11){Check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&interop_allocator)),"D3D11 return allocator");Check(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,interop_allocator.Get(),nullptr,IID_PPV_ARGS(&interop_list)),"D3D11 return list");Check(interop_list->Close(),"D3D11 return initial close");}
        ComPtr<ID3D12GraphicsCommandList> api_list=list;
        std::optional<native_identity::Binding> native_identity_binding;
        if(native_ngx && !api11) { if(!captured_native_list) throw std::runtime_error("ReShade returned no native NGX command list"); api_list=captured_native_list; }
        if(input_probe::ui_runtime && !api11 && !public_live) {
            auto* native=reinterpret_cast<ID3D12Device*>(input_probe::ui_runtime->get_device()->get_native());
            tmln_directml::Bind(device.Get(),native,input_probe::ui_runtime->get_device());
            ngx_observation::BindObjects(device.Get(),native,list.Get(),captured_native_list);
            native_identity_binding.emplace(list.Get(),captured_native_list,native_object_query);
            ReportGraphicsIdentity(device.Get(),native,list.Get(),captured_native_list);
        }
        auto gpu_event=CreateEventW(nullptr,FALSE,FALSE,nullptr); if(!gpu_event) throw std::runtime_error("NGX host GPU event failed");
        HostNgxApi ngx_api{d11.get(),provider,api_device.Get(),api_list.Get()};
        ngx_callbacks::Initialize(api_device.Get(),d11?d11->device.Get():nullptr);
        auto& parameters=feature_state.parameters;auto& evaluation_parameters=feature_state.evaluation_parameters;
        auto& feature=feature_state.feature;auto& scratch=feature_state.scratch;auto& scratch11=feature_state.scratch11;
        auto& evaluation_id=feature_state.evaluation_id;auto& evaluation_resets=feature_state.evaluation_resets;
        std::vector<ID3D12Resource*> parameter_resources={private_inputs[0].Get(),private_inputs[1].Get(),private_inputs[2].Get(),output.Get()};
        ngx_resources::Host additional;additional.scope=InputScope(*shared);additional.interop=api11;
        using Allocate=ngx_abi::ParameterFactory; using Create=ngx_abi::CreateFeature; using Evaluate=ngx_abi::EvaluateFeature;
        Kernel copy;
        std::cout<<"{\"event\":\"host_backend\",\"native_ngx\":"<<(native_ngx?"true":"false")<<",\"api_interface\":\""<<(effects_only?"reshade-effects":native_ngx?"ngx-driver":use_ngx?"ngx-proxy":"copy")<<"\",\"source_ngx_caller_available\":"<<(source_ngx_caller?"true":"false")<<"}"<<std::endl;
        auto activate_source_caller=[&]() {
            if(!source_ngx_caller || shared->input_stage!=0 || !ngx_replay::Enabled(replay_policy,ngx_observation::independent_input.load()))return;
            const auto source_runtime=ngx_entry::ObservedSourceApiPath(parameter_frame.source_api_runtime);
            if(use_ngx) {
                if(source_runtime.lexically_normal()!=std::filesystem::path(api_runtime_path).lexically_normal())throw std::runtime_error("Source NGX provider changed; rebuild the host before replaying its calls");
                return;
            }
            if(!slot.input.Joint() || package_directory.empty())throw std::runtime_error("Automatic source NGX caller requires joint input and its package directory");
            if(!input_probe::ui_runtime)throw std::runtime_error("Automatic source NGX caller lacks its ReShade scene runtime");
            // Add-ons see the simulated game's proxy objects. The driver-side
            // observer installed before their detours performs the conversion.
            api_device=device;api_list=list;
            api_runtime_path=source_runtime.native();ngx_search_path=package_directory;driver_map_path=source_driver_map_path;
            begin("source_ngx_provider_load");
            provider=modules.Load(api_runtime_path,"source-game-api");
            ngx_observation::Ngx(provider,true);
            begin("source_ngx_contract_selection");
            driver_mapping=ngx_driver::Select(provider,driver_map_path);ngx_driver::Print(*driver_mapping);
            native_ngx=true;use_ngx=true;ngx_api.module=provider;ngx_api.device=api_device.Get();ngx_api.list=api_list.Get();
            std::cout<<"{\"event\":\"host_source_ngx_caller\",\"sequence\":"<<diagnostic_sequence<<",\"source_sequence\":"<<shared->source_sequence<<",\"runtime\":"<<std::quoted(parameter_frame.source_api_runtime)<<",\"feature\":"<<static_cast<unsigned>(parameter_frame.feature)<<",\"feature_id\":"<<parameter_frame.feature_id<<",\"activated_by_actual_early_input\":true}"<<std::endl;
        };
        bool ngx_initialized=false;
        auto release_ngx_feature=[&](HostFeatureState& value) {
            ngx_observation::SourceRequestScope source_request;
            if(value.feature)NgxCheck(ngx_api.Get<ngx_abi::ReleaseFeature>("ReleaseFeature")(value.feature),"NGX host release");
            if(value.evaluation_parameters && value.evaluation_parameters!=value.parameters)
                NgxCheck(ngx_api.Get<ngx_abi::DestroyParameters>("DestroyParameters")(value.evaluation_parameters),"NGX evaluation parameters destroy");
            if(value.parameters)NgxCheck(ngx_api.Get<ngx_abi::DestroyParameters>("DestroyParameters")(value.parameters),"NGX host parameters destroy");
            twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)<<"{\"event\":\"host_source_feature_retired\",\"feature_id\":"<<value.feature_id<<"}"<<std::endl;
            value=HostFeatureState{};
        };
        auto initialize_ngx=[&]() {
            ngx_startup_diagnostics::ThreadPriorityScope feature_priority("ngx_feature_prepare",&ReportStartupPriority);
            creation_id=parameter_frame.creation.id;feature_id=parameter_frame.feature_id;
            evaluation_id=creation_id;evaluation_resets=parameter_frame.creation.resets;
            if(native_ngx && !ngx_initialized) {
                // Existing driver contract; external records can select known overrides.
                using Init=ngx_abi::DriverInit;
                const auto path_size=GetCurrentDirectoryW(0,nullptr);
                std::wstring runtime_directory(path_size,L'\0');
                if(!path_size || !GetCurrentDirectoryW(path_size,runtime_directory.data())) throw std::runtime_error("Native NGX runtime directory unavailable");
                const wchar_t* paths[]={ngx_search_path.empty()?runtime_directory.c_str():ngx_search_path.c_str()}; ngx_abi::Common info{}; info.paths={paths,1};
                std::cout<<"{\"event\":\"ngx_search_path\",\"path\":"<<std::quoted(input_probe::Utf8(paths[0]))<<"}"<<std::endl;
                begin("ngx_initialize");
                NgxCheck(ngx_api.InitDriver(231313132,L".",&info),ngx_api.Name("Init_Ext").c_str());
            } else if(!native_ngx && !ngx_initialized) {
                using Init=ngx_abi::InitProject;
                begin("ngx_initialize");
                NgxCheck(ngx_api.InitProject("37810661-e39c-4fda-9366-3ee89e52624d","Twinmeleon.NGX.PrivateHost",L"."),ngx_api.Name("Init_with_ProjectID").c_str());
            }
            ngx_initialized=true;
            begin("ngx_parameters_create");
            const auto parameter_factory=(native_ngx || parameter_frame.creation.prepopulated)?"GetCapabilityParameters":"AllocateParameters";
            NgxCheck(ngx_api.Get<Allocate>(parameter_factory)(&parameters),parameter_factory);
            begin("ngx_feature_create");
            if(parameter_frame.creation.resets) parameters->Reset();
            ngx_api.Apply(parameter_frame.creation,parameters,parameter_resources); parameters->Set("CreationNodeMask",1u); parameters->Set("VisibilityNodeMask",1u);
            feature_dimensions.Bind(parameter_frame.feature,parameter_frame.creation);
            if(native_ngx) {
                size_t bytes=0; NgxCheck(ngx_api.Get<ngx_abi::ScratchSize>("GetScratchBufferSize")(parameter_frame.feature,parameters,&bytes),ngx_api.Name("GetScratchBufferSize").c_str());
                if(bytes && !api11) {
                    D3D12_RESOURCE_DESC desc{}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width=bytes; desc.Height=desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                    scratch=Texture(device.Get(),desc,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                }
                if(api11)ngx_api.PrepareScratch(bytes,parameters,scratch11);else parameters->Set("Scratch",scratch.Get()); parameters->Set("Scratch.SizeInBytes",static_cast<unsigned long long>(bytes));
            }
            const auto result=ngx_api.Create(parameter_frame.feature,parameters,&feature);
            if(ngx_abi::Succeeded(result))evaluation_parameters=parameters;
            twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)<<"{\"event\":\"host_source_feature_created\",\"feature_id\":"<<feature_id<<",\"handle\":"<<reinterpret_cast<uintptr_t>(feature)<<",\"result\":"<<result<<"}"<<std::endl;
            feature_priority.Restore();
            return result;
        };
        if(!use_ngx || slot.input.Joint() || replay_policy==ngx_replay::Policy::never)copy.Init(device.Get(),color_copy_shader);
        std::unique_ptr<PresentScene> scene;
        auto initialize_scene=[&](unsigned sequence) {
            if(!input_probe::ui_addon_registered && !public_live)return;
            begin("present_route_create");
            DXGI_SWAP_CHAIN_DESC1 desc{};Check(runtime->GetDesc1(&desc),"NGX host scene swapchain description");
            if(desc.Width!=shared->output.Width || desc.Height!=shared->output.Height || desc.Format!=shared->output.Format) {
                Check(queue->Signal(prepare_complete.Get(),sequence),"NGX host scene preparation signal");WaitFence(prepare_complete.Get(),sequence,gpu_event,shared->deadline);
                scene.reset();
                if(public_live){public_probe->Resize(desc.BufferCount,static_cast<unsigned>(shared->output.Width),shared->output.Height,shared->output.Format,desc.Flags);input_probe::NativeRuntime(public_probe->Runtime());}
                else Check(runtime->ResizeBuffers(desc.BufferCount,static_cast<unsigned>(shared->output.Width),shared->output.Height,shared->output.Format,desc.Flags),"NGX host scene swapchain resize");
                std::cout<<"{\"event\":\"host_scene_format\",\"sequence\":"<<sequence<<",\"previous_format\":"<<desc.Format<<",\"format\":"<<shared->output.Format<<",\"width\":"<<shared->output.Width<<",\"height\":"<<shared->output.Height<<"}"<<std::endl;
            }
            if(scene){scene->Resume(sequence,output.Get(),private_inputs[1].Get());return;}
            initialize_ui();
            scene=std::make_unique<PresentScene>(); scene->Init(device.Get(),queue.Get(),runtime.Get(),output.Get(),private_inputs[1].Get(),input_probe::ui_runtime,device_provider,ui.get(),slot.input,d11.get(),public_live?public_probe.get():nullptr);
            std::cout<<"{\"event\":\"host_present_route\",\"returned_scene\":true,\"public_pre_gui\":true,\"split_boundaries\":"<<(slot.input.split_scene?"true":"false")<<",\"effect_verified\":false}"<<std::endl;
        };
        if(use_ngx && !input_probe::ui_addon_registered && !public_live)std::cout<<"{\"event\":\"host_warning\",\"code\":\"scene_present_unavailable\",\"detail\":\"Only NGX Output is returned; effects that require scene Present are not covered.\"}"<<std::endl;
        if(effects_only && !input_probe::ui_addon_registered && !public_live)throw std::runtime_error("ReShade effects processing requires the public scene runtime");
        preparation_priority.Restore();
        slot.host_pid=GetCurrentProcessId(); unsigned previous=slot.first_sequence-1,frame_count=0; bool first=true;
        // A game Present is a distinct boundary: several NGX evaluations may
        // precede it, and UI publication may still be owned by the source GPU.
        unsigned pending_ui=0,previous_present=0,menu_presents=0;
        std::unique_ptr<HostD3D11Menu> menu11;
        auto confirm_present=[&](bool menu_only) {
            const auto requested=slot.present_requested;
            twinmeleon::frame_timeline::Mark("host_present_request",requested);
            if(!requested || requested<=previous_present)throw std::runtime_error("Native Present frame identity is missing, duplicated or reordered");
            if(!previous_present || twmn_diagnostics::Detailed())twmn_diagnostics::Record(std::cout,previous_present!=0)<<"{\"event\":"<<std::quoted(previous_present?"host_game_present":"host_first_game_present")<<",\"game_frame\":"<<requested<<",\"scene_sequence\":"<<previous<<",\"menu_only_present\":"<<(menu_only?"true":"false")<<",\"ui_publication_pending\":"<<(pending_ui?"true":"false")<<"}"<<std::endl;
            previous_present=requested;slot.present_completed=requested;++slot.present_count;
            twinmeleon::frame_timeline::Mark("host_present_ready",requested);
            if(!SetEvent(present_ready))throw std::runtime_error("Native Present completion notification failed");
        };
        auto scene_presented=[&] {
            if(!ui_initialized)return;
            // Only acknowledge a real game request already received. A request
            // arriving later remains owned by the existing event loop below.
            const auto result=WaitForSingleObject(present_request,0);
            if(result==WAIT_OBJECT_0)confirm_present(false);
            else if(result!=WAIT_TIMEOUT)throw std::runtime_error("Native Present request poll win32="+std::to_string(GetLastError()));
        };
        auto next_input=[&]() {
            stage="input_or_ui_wait";
            for(;;) {
                const HANDLE events[]={failed_event,input_event,closing_event,source_process,ui_consumed,present_request,ui_request};
                const auto count=ui_initialized?7u:4u;
                const auto result=WaitForMultipleObjects(count,events,FALSE,Remaining(shared->deadline));
                if(result==WAIT_OBJECT_0 || wire->failed) throw std::runtime_error(std::string("NGX host failure lane ")+std::to_string(wire->failed-1)+": "+wire->lanes[wire->failed-1].error);
                if(result==WAIT_OBJECT_0+1) return true;
                if(result==WAIT_OBJECT_0+2) return false;
                if(result==WAIT_OBJECT_0+3) throw std::runtime_error("NGX source exited without a closing event");
                if(ui_initialized && result==WAIT_OBJECT_0+4) {
                    if(!pending_ui || wire->ui.outputs[lane].ui_consumed!=static_cast<LONG>(pending_ui))throw std::runtime_error("Native UI consumption has no matching publication");
                    pending_ui=0;continue;
                }
                if(ui_initialized && result==WAIT_OBJECT_0+5) {
                    const auto requested=slot.present_requested;
                    if(!requested || requested<=previous_present)throw std::runtime_error("Native Present frame identity is missing, duplicated or reordered: requested="+
                        std::to_string(requested)+", previous="+std::to_string(previous_present));
                    ui_deadline=shared->deadline;
                    // Scene routes already presented at their native input
                    // boundary. Only an NGX-only route needs this menu Present.
                    const bool menu_only=!scene && !slot.input.Joint();
                    if(menu_only) {
                        input_probe::PumpHostInput();begin("game_present");
                        {ngx_cost::Scope cost(ngx_cost::host_menu);
                            if(d11){if(!menu11){menu11=std::make_unique<HostD3D11Menu>();menu11->Init(d11.get(),device.Get(),runtime.Get(),input_probe::ui_runtime,device_provider);}menu11->Draw(*ui,requested,&UiRemaining,wire->ui.ui_pointer);}
                            else ui->Draw(requested,&UiRemaining,wire->ui.ui_pointer);
                        }
                        input_probe::PublishHostUi();++menu_presents;
                    } else if(!scene)throw std::runtime_error("Native Present requested before the lane's real scene Present");
                    confirm_present(menu_only);
                    continue;
                }
                if(ui_initialized && result==WAIT_OBJECT_0+6) {
                    if(pending_ui)throw std::runtime_error("Native UI publication is still in flight");
                    const auto requested=wire->lanes[lane].ui_requested;
                    ui_deadline=shared->deadline;
                    // Publishing the latest captured GUI never executes the
                    // plugin or pumps input for a second time in the same frame.
                    {ngx_cost::Scope cost(ngx_cost::host_ui_publish);ui->Publish(&UiRemaining);}pending_ui=requested;
                    wire->ui.outputs[lane].ui_ready=static_cast<LONG>(requested); SetEvent(ui_ready);
                    continue;
                }
                throw std::runtime_error("NGX host work wait result="+std::to_string(result));
            }
        };
        std::map<unsigned,unsigned> reported_writes;
        // A paused Present may service a real NGX input before its FX packet.
        // Keep its timing queries separate; both slots are reused thereafter.
        std::array<ngx_cost::GpuSpan,2> packet_costs,input_costs;
        bool ngx_startup_result_reported=false;
        auto publish_result=[&](unsigned sequence,unsigned result,unsigned writes,bool ngx_packet,bool scene_packet,ngx_cost::GpuSpan& input_cost,ngx_cost::GpuSpan& packet_cost) {
            if(source_ngx_caller && scene_packet)ngx_observation::ConfirmSceneRequest(sequence,writes);
            stage="gpu_completion";
            Check(queue->Signal(complete.Get(),sequence),"NGX host completion signal");
            // The source can record its same-frame continuation once the
            // output commands and completion fence are queued. Its GPU queue
            // waits on this fence before consuming the texture. Keep this
            // host's completion wait before retirement or recording reuse.
            slot.output_writes=writes;slot.additional_return_sequence=ngx_packet?sequence:0;slot.completed=sequence;
            twinmeleon::frame_timeline::Mark("host_output_ready",writes);
            if(!SetEvent(output_event))throw std::runtime_error("NGX host output notification failed");
            {ngx_cost::Scope cost(ngx_cost::host_finish,!first);WaitFence(complete.Get(),sequence,gpu_event,shared->deadline);}
            input_cost.Read(ngx_cost::host_input_gpu,ngx_cost::count);
            twinmeleon::frame_timeline::Mark("host_output_gpu_complete",sequence);
            if(ngx_packet && !ngx_startup_result_reported) {
                ngx_startup_result_reported=true;
                twmn_gpu_shutdown::Emit("{\"event\":\"host_startup_cpu\",\"stage\":\"first_ngx_output_complete\",\"sequence\":"+std::to_string(sequence)+",\"tick_ms\":"+std::to_string(GetTickCount64())+ngx_startup_diagnostics::CpuFields()+"}");
            }
            if(!first)packet_cost.Read(ngx_cost::host_packet_gpu);
            if(ngx_packet)additional.Retire(parameter_frame,[&](ID3D12Resource* resource){if(d11)d11->Retire(resource);});
            if(first)input_probe::ReportHostEnvironment();
            if(first || twmn_diagnostics::Detailed() || ngx_abi::Failed(result)) twmn_diagnostics::Record(std::cout,!first && !ngx_abi::Failed(result),ngx_abi::Failed(result)?twinmeleon::logging::Level::error:twinmeleon::logging::Level::info)<<"{\"event\":\"host_evaluate\",\"sequence\":"<<sequence<<",\"predecessor\":"<<slot.predecessor<<",\"source_sequence\":"<<shared->source_sequence<<",\"input_stage\":"<<shared->input_stage<<",\"result\":"<<result<<",\"gpu_fence\":"<<complete->GetCompletedValue()<<",\"ngx\":"<<(ngx_packet?"true":"false")<<",\"present\":"<<(scene_packet?"true":"false")<<",\"scene_loaded\":false}"<<std::endl;
            stage="output_consumption";
            const auto previous_writes=reported_writes.find(shared->input_stage);
            const bool changed_writes=previous_writes==reported_writes.end() || previous_writes->second!=writes;
            if(twmn_diagnostics::Detailed() || changed_writes) twmn_diagnostics::Record(std::cout,!changed_writes)<<"{\"event\":\"host_output_evidence\",\"sequence\":"<<sequence<<",\"source_sequence\":"<<shared->source_sequence<<",\"input_stage\":"<<shared->input_stage<<",\"writes\":"<<writes<<",\"resource\":"<<reinterpret_cast<uintptr_t>(output.Get())<<",\"gpu_completed\":true,\"contract\":\""<<(ngx_packet?"NGX Output with submitted processing commands":slot.input.split_scene && shared->input_stage==present_stage?"Present writes before FX":"scene target writes before GUI")<<"\"}"<<std::endl;
            reported_writes[shared->input_stage]=writes;
            {twinmeleon::frame_timeline::Scope timeline_ack("host_ack_wait");if(!wait(ack_event))throw std::runtime_error("NGX source closed before consuming output");}
            previous=sequence;first=false;++frame_count;
        };
        bool replay_suppression_reported=false;
        int reported_replay_owner=-1;
        int reported_replay_enabled=-1;
        auto& rejected_creation=feature_state.rejected;
        unsigned ngx_during_fx_wait=0;
        unsigned exchange_inputs_reported=0;
        auto process_input=[&](auto&& process,unsigned timing_slot) -> bool {
            auto& packet_cost=packet_costs[timing_slot];auto& input_cost=input_costs[timing_slot];
            twinmeleon::frame_timeline::Mark("host_input_begin");
            auto sequence=shared->sequence; ValidateLaneSequence(sequence,slot.submitted,slot.predecessor,previous);
            if(!slot.input.Consumes(shared->input_stage))
                throw std::runtime_error("Host input stage is outside this lane's contract");
            diagnostic_sequence=sequence; stage="input_transfer";
            if(!first) { Check(allocator->Reset(),"NGX host allocator reset"); Check(list->Reset(allocator.Get(),nullptr),"NGX host list reset"); Check(queue->Wait(consumed.Get(),previous),"NGX host previous output consumed wait"); }
            Check(queue->Wait(ready.Get(),sequence),"NGX host input ready wait");
            if(!first)parameter_frame=parameter_buffer.Read(*shared);
            auto& bank=bind_resources();
            activate_source_caller();
            feature_states.Sync(parameter_frame.lifetimes,release_ngx_feature);
            const bool replay_request=use_ngx && (!slot.input.Joint() || shared->input_stage==0) &&
                ngx_replay::Enabled(replay_policy,source_ngx_caller && ngx_observation::independent_input.load());
            if(replay_request) {
                if(parameter_frame.feature_id)feature_states.Select(parameter_frame.feature_id);else feature_states.SelectLocal();
                if(feature && !feature_state.reuse_reported) {
                    feature_state.reuse_reported=true;
                    twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)<<"{\"event\":\"host_source_feature_reused\",\"feature_id\":"<<feature_id<<",\"handle\":"<<reinterpret_cast<uintptr_t>(feature)<<"}"<<std::endl;
                }
            }
            const bool rejected_request=rejected_creation.Suppresses(parameter_frame.feature_id);
            const bool source_suppressed=(source_ngx_caller || use_ngx) && shared->input_stage==0
                && (!ngx_replay::Enabled(replay_policy,source_ngx_caller && ngx_observation::independent_input.load()) || rejected_request);
            bool ngx_packet=use_ngx && (!slot.input.Joint() || shared->input_stage==0) && !source_suppressed;
            if((source_ngx_caller || use_ngx) && shared->input_stage==0) {
                const int owner=source_ngx_caller && ngx_observation::independent_input.load();
                if(owner!=reported_replay_owner || int(!source_suppressed)!=reported_replay_enabled) {
                    twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)<<"{\"event\":\"host_ngx_replay_decision\",\"sequence\":"<<sequence<<",\"source_sequence\":"<<shared->source_sequence<<",\"policy\":\""<<ngx_replay::Name(replay_policy)<<"\",\"scene_owned_request\":"<<(owner?"true":"false")<<",\"replay_enabled\":"<<(!source_suppressed?"true":"false")<<",\"native_game_continues\":true}"<<std::endl;
                    reported_replay_owner=owner;
                    reported_replay_enabled=!source_suppressed;
                }
            }
            if(source_suppressed) {
                if(!replay_suppression_reported || twmn_diagnostics::Detailed())twmn_diagnostics::Record(std::cout,replay_suppression_reported,twinmeleon::logging::Level::info)<<"{\"event\":\"host_source_request_suppressed\",\"sequence\":"<<sequence<<",\"source_sequence\":"<<shared->source_sequence<<",\"feature_id\":"<<parameter_frame.feature_id<<",\"input_stage\":0,\"reason\":\""<<(replay_policy==ngx_replay::Policy::never?"user_disabled_replay":rejected_request?"auto_creation_rejected":"observed_scene_owned_request")<<"\",\"native_game_continues\":true}"<<std::endl;
                replay_suppression_reported=true;
            } else if(shared->input_stage==ngx_stage)replay_suppression_reported=false;
            const bool scene_packet=!slot.input.Joint() || shared->input_stage!=ngx_stage;
            packet_cost.Begin(device.Get(),queue.Get(),list.Get());
            input_cost.Begin(device.Get(),queue.Get(),list.Get());
            parameter_resources={private_inputs[0].Get(),private_inputs[1].Get(),private_inputs[2].Get(),output.Get()};
            if(ngx_packet) {
                additional.CopyInputs(device.Get(),adapter.Get(),list.Get(),api_list.Get(),pid,lane,parameter_frame,parameter_resources,captured_native_list);
                const auto observation_count=std::count_if(parameter_frame.resources.begin(),parameter_frame.resources.end(),[](const auto& r){return r.observation;});
                static unsigned observation_reports=0;
                if(observation_count && observation_reports++%300==0){
                    const auto eight_bytes=std::count_if(parameter_frame.resources.begin(),parameter_frame.resources.end(),[](const auto& r){return r.observation && r.desc.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER && r.desc.Width==8;});
                    twmn_diagnostics::Record(std::cout,false)<<"{\"event\":\"host_observation_contract\",\"sequence\":"<<sequence<<",\"source_sequence\":"<<shared->source_sequence<<",\"observation_buffers\":"<<observation_count<<",\"eight_byte_buffers\":"<<eight_bytes<<",\"writeback\":false}"<<std::endl;
                }
                if(twmn_diagnostics::Detailed()) {
                    const auto observed=std::count_if(parameter_frame.resources.begin(),parameter_frame.resources.end(),[](const auto& r){return r.observation;});
                    twmn_diagnostics::Record(std::cout)<<"{\"event\":\"host_observation_inputs\",\"sequence\":"<<sequence<<",\"source_sequence\":"<<shared->source_sequence<<",\"observation_buffers\":"<<observed<<",\"writeback\":false}"<<std::endl;
                }
            }
            bank.CopyInputs(list.Get(),api11);
            input_cost.End(list.Get());
            auto writable=Transition(output.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS); list->ResourceBarrier(1,&writable);
            unsigned result=1;
            unsigned output_writes=0;
            bool scene_returned=false;
            bool creation_declined=false;
            auto return_from11=[&] {if(d11){d11->To12();auto writable11=Transition(output.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);list->ResourceBarrier(1,&writable11);}};
            if(ngx_packet) {
                if(d11) {
                    auto common=Transition(output.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COMMON);list->ResourceBarrier(1,&common);
                    Check(list->Close(),"D3D11 input submit close");ID3D12CommandList* inputs_ready[]={list.Get()};queue->ExecuteCommandLists(1,inputs_ready);
                    allocator.Swap(interop_allocator);list.Swap(interop_list);
                    Check(allocator->Reset(),"D3D11 return allocator reset");Check(list->Reset(allocator.Get(),nullptr),"D3D11 return list reset");d11->To11();
                }
                ngx_observation::SourceRequestScope source_request;
                if(!feature){
                    const auto created=initialize_ngx();
                    if(ngx_abi::Failed(created)) {
                        const auto device_status=d11?d11->device->GetDeviceRemovedReason():device->GetDeviceRemovedReason();
                        if(!rejected_creation.Decline(replay_policy,slot.input.Joint() && input_probe::ui_runtime,parameter_frame.feature_id,created,device_status,feature))
                            NgxCheck(created,ngx_api.Name("CreateFeature").c_str());
                        creation_declined=true;ngx_packet=false;
                        twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::warn)<<"{\"event\":\"host_optional_ngx_create_failed\",\"sequence\":"<<sequence<<",\"source_sequence\":"<<shared->source_sequence<<",\"feature_id\":"<<parameter_frame.feature_id
                            <<",\"operation\":"<<std::quoted(ngx_api.Name("CreateFeature"))<<",\"result\":"<<created<<",\"device_status\":"<<static_cast<unsigned>(device_status)<<",\"partial_feature\":false,\"input_stage\":0,\"policy\":\"auto\",\"scene_continues\":true,\"native_game_continues\":true}"<<std::endl;
                        return_from11();
                    } else {if(d11)ngx_output::d3d11::InstallDriverCommands();else ngx_output::driver12::Install();}
                }
                if(ngx_packet) {
                stage="evaluation_parameters";
                const auto& block=parameter_frame.evaluation;
                if(block.id!=evaluation_id) {
                    if(evaluation_parameters!=parameters) NgxCheck(ngx_api.Get<ngx_abi::DestroyParameters>("DestroyParameters")(evaluation_parameters),"NGX previous evaluation parameters destroy");
                    if(block.id==creation_id) evaluation_parameters=parameters;
                    else {
                        const auto parameter_factory=(native_ngx || block.prepopulated)?"GetCapabilityParameters":"AllocateParameters";
                        NgxCheck(ngx_api.Get<Allocate>(parameter_factory)(&evaluation_parameters),"NGX evaluation parameters create");
                    }
                    evaluation_id=block.id; evaluation_resets=0;
                }
                if(block.resets!=evaluation_resets) { evaluation_parameters->Reset(); evaluation_resets=block.resets; }
                ngx_api.Apply(block,evaluation_parameters,parameter_resources,scratch.Get(),scratch11.Get());
                if(!api11)feature_dimensions.RestoreQueryResult(evaluation_parameters,shared->output);
                ngx_pixels::TrackHistory(shared->source_sequence);
                ngx_model_arguments::context.active=ngx_pixels::ParameterEvidence(evaluation_parameters,block,shared->source_sequence,true,shared->diagnostic_pixels!=0);
                if(twmn_diagnostics::Detailed()) twmn_diagnostics::Record(std::cout)<<"{\"event\":\"host_parameters\",\"sequence\":"<<sequence<<",\"creation_id\":"<<creation_id<<",\"evaluation_id\":"<<block.id<<",\"resets\":"<<block.resets<<",\"creation_count\":"<<parameter_frame.creation.values.size()<<",\"evaluation_count\":"<<block.values.size()<<"}"<<std::endl;
                begin("ngx_evaluate");
                if(d11) {
                    ID3D11Resource* contract_output=nullptr;NgxCheck(evaluation_parameters->Get("Output",&contract_output),"D3D11 NGX output binding");
                    if(contract_output!=d11->View(output.Get()))throw std::runtime_error("D3D11 NGX output differs from delegated output");
                    // Observe the public native context used at the driver boundary.
                    // GetDevice on a proxied resource may intentionally return its wrapper.
                    auto* context=ngx_observation::native_context11?ngx_observation::native_context11:d11->context.Get();
                    ngx_output::d3d11::Begin(contract_output,context,true,d11->context.Get());
                } else {
                ID3D12Resource* contract_output=nullptr;
                NgxCheck(evaluation_parameters->Get("Output",&contract_output),"NGX output contract binding");
                if(contract_output!=output.Get())throw std::runtime_error("NGX Output binding differs from the delegated output resource");
                ngx_output::Begin(output.Get(),captured_native_list?captured_native_list:api_list.Get(),api_list.Get());
                }
                ngx_model_arguments::Discover(ngx_observation::resolve_export);
                {ngx_model_arguments::Scope model_scope;ngx_model_arguments::context.source=shared->source_sequence;ngx_model_arguments::context.call=0;ngx_model_arguments::context.host=true;
                ngx_cost::Scope cost(ngx_cost::host_evaluate,!first);result=static_cast<unsigned>(ngx_api.Evaluate(feature,evaluation_parameters));} NgxCheck(static_cast<ngx_abi::Result>(result),"NGX host evaluate");
                ngx_output::CloseRecording();
                return_from11();
                }
            }
            if(!ngx_packet)copy.Draw(device.Get(),list.Get(),private_inputs[0].Get(),private_inputs[0]->GetDesc().Format,output.Get(),shared->input_width,shared->input_height,static_cast<unsigned>(shared->output.Width),shared->output.Height);
            stage="evaluation_submit";
            packet_cost.End(list.Get());
            if(ngx_packet){ngx_cost::Scope cost(ngx_cost::host_additional_finish,!first);additional.FinishEvaluation(device.Get(),queue.Get(),list.Get(),allocator.Get(),parameter_frame,shared->deadline);}
            writable=Transition(output.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COMMON); list->ResourceBarrier(1,&writable); Check(list->Close(),"NGX host list close"); ID3D12CommandList* submitted[]={list.Get()};
            {twinmeleon::frame_timeline::Scope submission("host_packet_submit",1);queue->ExecuteCommandLists(1,submitted);}
            if(ngx_packet)output_writes=ngx_output::Completed();
            if(scene_packet)initialize_scene(sequence);
            if(scene && scene_packet) {
                if(ui_initialized) input_probe::PumpHostInput();
                else { MSG message; while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) { TranslateMessage(&message); DispatchMessageW(&message); } }
                begin("scene_present");
                PresentScene::Exchange exchange;
                if(slot.input.split_scene && shared->input_stage==present_stage)exchange=[&](PresentScene& current,unsigned writes) {
                    publish_result(sequence,1,writes,false,true,input_cost,packet_cost);
                    for(;;) {
                        if(!next_input())return false;
                        refresh_input();
                        if(exchange_inputs_reported++<32)twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)
                            <<"{\"event\":\"host_scene_wait_input\",\"present_sequence\":"<<sequence
                            <<",\"sequence\":"<<shared->sequence<<",\"predecessor\":"<<slot.predecessor
                            <<",\"previous\":"<<previous<<",\"input_stage\":"<<shared->input_stage
                            <<",\"source_sequence\":"<<shared->source_sequence<<",\"source_awaiting_effects\":"<<slot.awaiting_effects<<"}"<<std::endl;
                        if(shared->input_stage!=ngx_stage)break;
                        // Reuse the ordinary NGX processing and acknowledgement.
                        // It does not resume, consume or replace this Present's FX.
                        if(!process(process,1))return false;
                        if(++ngx_during_fx_wait==1)twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)
                            <<"{\"event\":\"host_ngx_during_fx_wait\",\"present_sequence\":"<<sequence
                            <<",\"ngx_sequence\":"<<previous<<",\"source_sequence\":"<<shared->source_sequence
                            <<",\"awaiting_effects_preserved\":true}"<<std::endl;
                    }
                    sequence=shared->sequence;diagnostic_sequence=sequence;
                    ValidateLaneSequence(sequence,slot.submitted,slot.predecessor,previous);
                    if(!slot.input.Consumes(shared->input_stage))
                        throw std::runtime_error("Host FX input is outside this lane's contract");
                    if(shared->input_stage!=effects_stage)throw std::runtime_error("Scene Present continuation requires FX; received stage="+
                        std::to_string(shared->input_stage)+" sequence="+std::to_string(sequence)+" previous="+std::to_string(previous)+
                        " source_awaiting="+std::to_string(slot.awaiting_effects));
                    stage="effects_input_transfer";
                    Check(allocator->Reset(),"FX input allocator reset");Check(list->Reset(allocator.Get(),nullptr),"FX input list reset");
                    Check(queue->Wait(consumed.Get(),previous),"FX previous output consumed wait");Check(queue->Wait(ready.Get(),sequence),"FX input ready wait");
                    parameter_frame=parameter_buffer.Read(*shared);
                    auto& effects_bank=bind_resources();
                    input_cost.Begin(device.Get(),queue.Get(),list.Get());
                    effects_bank.CopyInputs(list.Get(),api11);
                    input_cost.End(list.Get());
                    auto change=Transition(output.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);list->ResourceBarrier(1,&change);
                    copy.Draw(device.Get(),list.Get(),private_inputs[0].Get(),private_inputs[0]->GetDesc().Format,output.Get(),shared->input_width,shared->input_height,static_cast<unsigned>(shared->output.Width),shared->output.Height);
                    change=Transition(output.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COMMON);list->ResourceBarrier(1,&change);
                    Check(list->Close(),"FX input list close");ID3D12CommandList* submitted[]={list.Get()};
                    {twinmeleon::frame_timeline::Scope submission("host_fx_input_submit",1);queue->ExecuteCommandLists(1,submitted);}
                    // D3D12 scene callbacks submit to this swapchain's queue:
                    // queue order already places them after the fresh input.
                    // D3D11 must finish the cross-API preparation before To11.
                    if(d11) {
                        Check(queue->Signal(prepare_complete.Get(),sequence),"FX input preparation signal");
                        WaitFence(prepare_complete.Get(),sequence,gpu_event,shared->deadline);
                    }
                    ngx_observation::Context("scene_fx",sequence);
                    current.Resume(sequence,output.Get(),private_inputs[1].Get());
                    if(twmn_diagnostics::Detailed()) twmn_diagnostics::Record(std::cout)<<"{\"event\":\"host_scene_resume\",\"sequence\":"<<sequence<<",\"present_sequence\":"<<previous<<",\"source_sequence\":"<<shared->source_sequence<<",\"input_stage\":"<<shared->input_stage<<",\"fresh_input\":true}"<<std::endl;
                    return true;
                };
                std::function<void(unsigned)> return_effects;
                // FX output is complete before GUI. Reuse the split-scene
                // return handshake so menu capture does not delay scene return;
                // the real game-Present handshake still awaits this Draw.
                if(slot.input.split_scene || shared->input_stage==effects_stage)return_effects=[&](unsigned writes) {publish_result(sequence,1,writes,false,true,input_cost,packet_cost);scene_returned=true;};
                ui_deadline=shared->deadline; {ngx_cost::Scope cost(ngx_cost::host_scene,!first);output_writes|=scene->Draw(sequence,&UiRemaining,wire->ui.ui_pointer,std::move(exchange),std::move(return_effects),scene_presented);}
                if(scene->Closed())return false;
                if(ui_initialized) input_probe::PublishHostUi();
            }
            if(!scene_returned)publish_result(sequence,result,output_writes,ngx_packet,scene && scene_packet,input_cost,packet_cost);
            if(creation_declined) {
                ngx_observation::SourceRequestScope source_request;
                // publish_result has awaited this packet's GPU completion, so
                // even a rejected create cannot retire its scratch in flight.
                NgxCheck(ngx_api.Get<ngx_abi::DestroyParameters>("DestroyParameters")(parameters),"Rejected NGX creation parameters destroy");
                parameters=nullptr;scratch.Reset();scratch11.Reset();
                twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)<<"{\"event\":\"host_optional_ngx_cleanup\",\"sequence\":"<<sequence<<",\"gpu_completed\":true,\"parameters_destroyed\":true}"<<std::endl;
            }
            if(const auto summary=ngx_cost::Summary(lane?"host-b":"host-a");!summary.empty())std::cout<<"{\"event\":\"runtime_cost\""<<summary<<",\"ngx_feature\":"<<static_cast<unsigned>(parameter_frame.feature)<<",\"ngx_provider_enabled\":"<<(use_ngx?"true":"false")<<"}"<<std::endl;
            if(!slot.input.Joint() && !ui_initialized && runtime && !scene) { MSG message; while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) { TranslateMessage(&message); DispatchMessageW(&message); } Check(runtime->Present(0,0),"NGX host runtime frame present"); }
            return true;
        };
        do {
            refresh_input();
            if(!process_input(process_input,0))break;
        } while(next_input());
        begin("shutdown");
        shutdown_objects.started=true;shutdown_objects.window.emplace();
        const auto checkpoint=[&](const char* phase){twmn_gpu_shutdown::Checkpoint("host",phase,device.Get(),
            {{"input_ready",ready.Get(),previous},{"processing_complete",complete.Get(),previous},{"source_consumed",consumed.Get(),previous}},
            {{"output",output.Get()},{"private_color",private_inputs[0].Get()},{"private_depth",private_inputs[1].Get()},{"private_motion",private_inputs[2].Get()}},d11?d11->device.Get():nullptr);};
        checkpoint("before_transport_consume_wait");
        begin("shutdown_gpu_drain");
        WaitFence(consumed.Get(),previous,gpu_event,shared->deadline);
        if(ui)ui->FinishPublication(Remaining(shared->deadline));
        checkpoint("after_transport_consume_wait");
        begin("shutdown_driver_prepare");
        checkpoint("before_driver_shutdown_prepare");
        if(use_ngx && !native_ngx && !driver_map_path.empty())ngx_driver::objects::PrepareLoadedProxyShutdown();
        checkpoint("after_driver_shutdown_prepare");
        begin("shutdown_feature");
        if(effects_only) input_probe::ReportHostEnvironment("before_runtime_destroy");
        if(feature_states.Size()) {
            ngx_observation::SourceRequestScope source_request;
            std::cout<<"{\"event\":\"host_lifecycle\",\"step\":\"release_feature\",\"begin\":true}"<<std::endl;
            checkpoint("before_feature_release");
            feature_states.Clear(release_ngx_feature);
            checkpoint("after_feature_release");
            std::cout<<"{\"event\":\"host_lifecycle\",\"step\":\"destroy_parameters\",\"begin\":true}"<<std::endl;
        }
        if(ngx_initialized) {
            ngx_observation::SourceRequestScope source_request;
            std::cout<<"{\"event\":\"host_lifecycle\",\"step\":\"shutdown_device\",\"begin\":true}"<<std::endl;
            checkpoint("before_ngx_shutdown");
            if(driver_mapping) {
                unsigned driver_output=0;
                NgxCheck(ngx_api.Shutdown(true,&driver_output),ngx_api.Name("Shutdown1").c_str());
            } else NgxCheck(ngx_api.Shutdown(false,nullptr),"NGX host shutdown");
            checkpoint("after_ngx_shutdown");
            std::cout<<"{\"event\":\"host_lifecycle\",\"step\":\"shutdown_device\",\"begin\":false}"<<std::endl;
        }
        begin("shutdown_runtime");
        checkpoint("before_runtime_release");
        menu11.reset();scene.reset();
        if(ui) { input_probe::DetachHostInput(); ui->ReleaseRuntime(); ui.reset(); }
        if(shared->native_ui || native_ngx) input_probe::DetachNativeUi();
        if(public_live){public_probe->Close();input_probe::ui_runtime=nullptr;}
        runtime.Reset(); if(runtime_window && !public_live && !DestroyWindow(runtime_window)) throw std::runtime_error("NGX host runtime destroy failed");
        checkpoint("after_runtime_release");
        {std::ostringstream row;row<<"{\"event\":\"host_shutdown\",\"frames\":"<<frame_count<<",\"last_sequence\":"<<previous<<",\"game_presents\":"<<slot.present_count<<",\"last_game_frame\":"<<previous_present<<",\"menu_presents\":"<<menu_presents<<",\"generation\":"<<shared->generation<<",\"normal\":true}";twmn_gpu_shutdown::Emit(row.str());}
        begin("shutdown_handles");
        for(auto handle:{input_event,output_event,closing_event,ack_event,registered,source_process,gpu_event,fence_handle,ui_request,ui_ready,ui_consumed,present_request,present_ready,failed_event,lane_failed_event}) if(handle) CloseHandle(handle); UnmapViewOfFile(wire?wire:shared); CloseHandle(mapping); return 0;
    } catch(const std::runtime_error& error) {
        std::cerr<<error.what()<<std::endl;
        twmn_gpu_shutdown::Emit("{\"event\":\"host_error\",\"stage\":"+twmn_gpu_shutdown::Quote(stage)+",\"lane\":"+std::to_string(lane)+",\"generation\":"+std::to_string(transport_generation)+",\"sequence\":"+std::to_string(diagnostic_sequence)+",\"tick_ms\":"+std::to_string(GetTickCount64())+",\"detail\":"+twmn_gpu_shutdown::Quote(error.what())+"}",true);
        if(wire && lane<2) { strncpy_s(wire->lanes[lane].error,error.what(),_TRUNCATE); InterlockedExchange(&wire->lanes[lane].failed,1); } if(lane_failed_event) SetEvent(lane_failed_event); return 2;
    }
}
