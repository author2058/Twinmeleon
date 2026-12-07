// Dual NR source module; compiled into the product add-on without SDK linkage.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <d3d11_4.h>
#include <imgui.h>
#include <reshade.hpp>
#include "ngx_abi.hpp"
#include "../../../src/backends/reshade/dual_nr_hook_symbols.h"
#include <MinHook.h>
#include <atomic>
#include <cstring>
#include <cwchar>
#include <cstdio>
#include <mutex>
#include <optional>
#include <map>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>
#include <filesystem>
#include "../diagnostic_logging.hpp"
#include "continuation.hpp"
#include "source_initial_resource_state.hpp"
#include "host_source.hpp"
#include "source_d3d11.hpp"
#include "host_graphics_identity.hpp"
#include "source_entry_router.hpp"
#include "audience_fg_pipeline.hpp"
#include "source_presentation.hpp"
#include "source_presentation_metadata.hpp"
#include "source_frame_clock.hpp"
#include "source_reshade.hpp"
#include "independent_scene.hpp"
#include "parameter_observer.hpp"
#include "../../../src/discovery/d3d12_downstream_replay.hpp"
#include "source_resource_audit.hpp"
#include "diagnostic_menu.hpp"
#include "managed_hosts.hpp"
#include "environment_panel.hpp"
#include "plugin_environment_panel.hpp"
#include "workspace_migration.hpp"
#include "native_ui_presenter.hpp"
#include "../../../src/input/wipe_motion_controller.hpp"
#include "../../../src/input/windows_keyboard.hpp"
#include "../../../src/ui/dual_nr_ui_bridge.hpp"
#include "../../../src/control/plugin_commands.hpp"
#include "../../../src/backends/reshade/addon_modules.hpp"
#include "../../../src/backends/reshade/game_post_effects_session.hpp"
#include "../../../src/discovery/d3d12_action_hook_state.hpp"
#include "../input-probe/diagnostic_image_encoding_core.hpp"
#include "../input-probe/diagnostic_surface_snapshot.hpp"
#include "source_native_context.hpp"
#include "source_d3d12_validation.hpp"
#include "source_shader_usage.hpp"
#include "source_root_signature.hpp"
#include "source_descriptor_views.hpp"
#include "source_existing_render_targets.hpp"
#include "source_descriptor_copies.hpp"

namespace {
using Create = ngx_abi::CreateFeature;
using Evaluate = ngx_abi::EvaluateFeature;
using Release = ngx_abi::ReleaseFeature;
using ParameterFactory=ngx_abi::Result(__cdecl*)(ngx_abi::Parameters**);
using ParameterDestroy=ngx_abi::DestroyParameters;
struct FeatureParameters { ngx_abi::Feature feature{}; ngx_parameters::Snapshot creation; unsigned long long id=0; std::vector<Microsoft::WRL::ComPtr<IUnknown>> resources; bool evaluated=false; std::shared_ptr<const ngx_parameters::FeatureLease> lifetime; };
std::map<std::pair<HMODULE,const void*>,FeatureParameters> feature_parameters;
unsigned long long next_feature_id=0;
HANDLE log_handle = INVALID_HANDLE_VALUE;
std::mutex log_mutex, state_mutex;
std::atomic<unsigned long long> sequence{}, evaluations{}, resource_counter{};
std::atomic<bool> processing_failed{};
unsigned capture_evaluations = 30;
bool manual = false;
bool normal_startup=false,normal_configuration_attempted=false;
HMODULE addon_module=nullptr;
std::filesystem::path normal_session_path;
std::string normal_error;
bool failed_session_retirement=false;
std::array<std::string,2> lane_errors;
unsigned failed_lane_retirement=0;
ngx_environment::Panel environment_panel;
bool ui_enabled=true,save_pending_selection=false,selection_retiring=false;
unsigned selection_changes=0;
twinmeleon::ui::comparison_output_status output_status;
std::string audience_status_error;
std::string audience_pending_error;
unsigned audience_status_failed=0;
std::optional<ngx_environment::Session> saved_selection;
std::optional<ngx_environment::Session> pending_session;
ngx_environment::CatalogPanel plugin_catalog;
struct SessionExercise {
    std::vector<ngx_environment::Session> selections;
    std::map<std::string,unsigned> menu_keys;
    std::filesystem::path start_gate;
    size_t next=0;
    std::optional<unsigned long long> stage_begin;
    bool menus_sent=false,done=false,save_selection=false;
} session_exercise;
HWND source_window = nullptr;
bool close_requested = false;
bool snapshot_requested = false, snapshot_done = false;
unsigned long long warmup_ms=0;
unsigned long long snapshot_after_ms=25000,capture_start_tick=0;
std::atomic<unsigned long long> first_evaluate_tick{}, source_calls{};
std::atomic<unsigned long long> game_ngx_calls{};
std::atomic<unsigned long long> ngx_status_previous_calls{};
std::atomic<bool> ngx_status_running{};
void UpdateGameNgxActivity() {
    const auto calls=game_ngx_calls.load(std::memory_order_relaxed);
    ngx_status_running.store(calls!=ngx_status_previous_calls.exchange(calls,std::memory_order_relaxed),std::memory_order_relaxed);
}
std::atomic<bool> warmup_complete{};
struct ListState { unsigned long long reset{}, evaluates{}; };
std::unordered_map<unsigned long long, ListState> lists;
std::mutex hook_mutex;
std::mutex swapchain_mutex;
ngx_source::PresentationMetadata source_presentations;
std::map<reshade::api::swapchain*,std::vector<ID3D12Resource*>> swapchain_buffers;
struct PresentState { unsigned long long evaluation{}, returned{}, source_calls{}; unsigned frame=0; };
unsigned present_frame=0;
ngx_host::SourceFrameClock source_frames;
twinmeleon::ui::dual_nr_overlay_snapshot completed_overlay;
std::map<reshade::api::swapchain*,PresentState> present_states;
reshade::api::effect_runtime* scene_resume_pending=nullptr;
LARGE_INTEGER qpc_frequency{};
bool hook_attempted = false;
bool CaptureActive(unsigned long long evaluation) { return evaluation<=capture_evaluations || (snapshot_requested && !snapshot_done); }
bool minhook_initialized=false;
using Committed = HRESULT(STDMETHODCALLTYPE*)(ID3D12Device*,const D3D12_HEAP_PROPERTIES*,D3D12_HEAP_FLAGS,const D3D12_RESOURCE_DESC*,D3D12_RESOURCE_STATES,const D3D12_CLEAR_VALUE*,REFIID,void**);
using Placed = HRESULT(STDMETHODCALLTYPE*)(ID3D12Device*,ID3D12Heap*,UINT64,const D3D12_RESOURCE_DESC*,D3D12_RESOURCE_STATES,const D3D12_CLEAR_VALUE*,REFIID,void**);
Committed original_committed=nullptr; Placed original_placed=nullptr;
using SignatureCreate=HRESULT(STDMETHODCALLTYPE*)(ID3D12Device*,const D3D12_COMMAND_SIGNATURE_DESC*,ID3D12RootSignature*,REFIID,void**);
SignatureCreate original_signature_create=nullptr;
using Uav = void(STDMETHODCALLTYPE*)(ID3D12Device*,ID3D12Resource*,ID3D12Resource*,const D3D12_UNORDERED_ACCESS_VIEW_DESC*,D3D12_CPU_DESCRIPTOR_HANDLE);
Uav original_audit_uav=nullptr;
void STDMETHODCALLTYPE ObserveAuditUav(ID3D12Device* device,ID3D12Resource* resource,ID3D12Resource* counter,const D3D12_UNORDERED_ACCESS_VIEW_DESC* desc,D3D12_CPU_DESCRIPTOR_HANDLE handle) {
    original_audit_uav(device,resource,counter,desc,handle);
    twinmeleon::downstream_replay::view(device,handle,3,resource,counter,desc);
    ngx_resource_audit::CounterView(resource,counter,desc);
}
HRESULT STDMETHODCALLTYPE ObserveCommitted(ID3D12Device* device,const D3D12_HEAP_PROPERTIES* heap,D3D12_HEAP_FLAGS flags,const D3D12_RESOURCE_DESC* desc,D3D12_RESOURCE_STATES state,const D3D12_CLEAR_VALUE* clear,REFIID iid,void** output) {
    const auto result=original_committed(device,heap,flags,desc,state,clear,iid,output);
    if(SUCCEEDED(result) && output && *output && iid==__uuidof(ID3D12Resource)) {
        auto* resource=static_cast<ID3D12Resource*>(*output);
        continuation::InitialState(resource,state);twinmeleon::downstream_replay::created(resource,state);ngx_raytracing_observation::Created(resource,state);
    }
    if(SUCCEEDED(result) && output && *output)ngx_resource_audit::RawCreated(static_cast<IUnknown*>(*output),desc,state,"committed");
    return result;
}
HRESULT STDMETHODCALLTYPE ObservePlaced(ID3D12Device* device,ID3D12Heap* heap,UINT64 offset,const D3D12_RESOURCE_DESC* desc,D3D12_RESOURCE_STATES state,const D3D12_CLEAR_VALUE* clear,REFIID iid,void** output) {
    const auto result=original_placed(device,heap,offset,desc,state,clear,iid,output);
    if(SUCCEEDED(result) && output && *output && iid==__uuidof(ID3D12Resource)) {
        auto* resource=static_cast<ID3D12Resource*>(*output);
        continuation::InitialState(resource,state);twinmeleon::downstream_replay::created(resource,state);ngx_raytracing_observation::Created(resource,state);
    }
    if(SUCCEEDED(result) && output && *output)ngx_resource_audit::RawCreated(static_cast<IUnknown*>(*output),desc,state,"placed");
    return result;
}
// Self-owned public D3D12 private-data keys join proxy and native observations.
const GUID list_key = {0x37810661,0xe39c,0x4fda,{0x93,0x66,0x3e,0xe8,0x9e,0x52,0x62,0x4d}};
const GUID resource_key = {0xd0dd901b,0xb3cb,0x42d7,{0x83,0x38,0x82,0xc6,0x52,0xeb,0xb1,0x45}};

void WriteRecord(const char* event, const std::string& fields, bool mandatory=false) {
    if(!mandatory && twmn_diagnostics::IsTraceEvent(event) && !twmn_diagnostics::SelectedTraceEvent(event))return;
    if(std::strcmp(event,"observer_error")==0) processing_failed=true;
    if(normal_startup) {
        auto level=twinmeleon::logging::EventLevel(event);
        if(mandatory && level==twinmeleon::logging::Level::trace)level=twinmeleon::logging::Level::error;
        if(!twinmeleon::logging::Enabled(level))return;
        std::scoped_lock lock(log_mutex);
        const auto row="{\"sequence\":"+std::to_string(++sequence)+",\"event\":\""+event+"\",\"thread\":"+std::to_string(GetCurrentThreadId())+",\"tick_ms\":"+std::to_string(GetTickCount64())+fields+"}";
        if(level>=twinmeleon::logging::Level::error)twinmeleon::logging::Checkpoint(level,row);
        else twinmeleon::logging::Write(level,row,!mandatory);
        return;
    }
    if(log_handle==INVALID_HANDLE_VALUE) return;
    std::scoped_lock lock(log_mutex);
    auto append=[&](const char* name,const std::string& detail,bool trace) {
        std::ostringstream row;
        row << "{\"sequence\":" << sequence+1 << ",\"event\":\"" << name
            << "\",\"thread\":" << GetCurrentThreadId() << ",\"tick_ms\":" << GetTickCount64()
            << detail << "}\n";
        const auto text=row.str();
        if(trace && !twmn_diagnostics::ReserveTrace(text.size())) return;
        ++sequence; DWORD written=0;
        if(!WriteFile(log_handle,text.data(),static_cast<DWORD>(text.size()),&written,nullptr) || written!=text.size()) {
            reshade::log::message(reshade::log::level::error,"NGX probe log write failed");
        }
    };
    append(event,fields,!mandatory && twmn_diagnostics::IsTraceEvent(event));
    if(const auto stopped=twmn_diagnostics::StopFields(); !stopped.empty()) append("trace_stopped",stopped,false);
}
void Write(const char* event, const std::string& fields = {}) {
    if(twmn_diagnostics::ShouldWrite(event)) WriteRecord(event,fields);
}
std::string Pointer(const void* value) {
    std::ostringstream text; text << '"' << "0x" << std::hex << reinterpret_cast<uintptr_t>(value) << '"'; return text.str();
}
std::string JsonString(const std::string& value) {
    std::string result = "\"";
    for (const unsigned char c : value) {
        if (c == '\\' || c == '"') { result += '\\'; result += static_cast<char>(c); }
        else if (c < 0x20) { char encoded[7]{}; sprintf_s(encoded, "\\u%04x", c); result += encoded; }
        else result += static_cast<char>(c);
    }
    return result + '"';
}
void ReportSourceFailure(const char* operation,const std::runtime_error& error) {
    normal_error=error.what();processing_failed=true;
    WriteRecord("observer_error",",\"operation\":"+JsonString(operation)+",\"detail\":"+JsonString(normal_error),true);
    reshade::log::message(reshade::log::level::error,normal_error.c_str());
}
void ReportAudienceFrameUnavailable(const char* boundary,const std::string& detail) {
    audience_pending_error=detail;
    // A private audience failure is already stopped and diagnosed by its owner.
    // It must not take down native rendering or unrelated host input processing.
    Write("audience_frame_error",",\"operation\":"+JsonString(boundary)+",\"detail\":"+
        JsonString(detail)+",\"action\":\"preserve_native_frame\",\"host_processing_stopped\":false");
}
std::string ModulePath(HMODULE module) {
    std::vector<wchar_t> path(32768); const auto length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= 32768) return {};
    const auto bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path.data(), static_cast<int>(length), nullptr, 0, nullptr, nullptr);
    std::string result(bytes, '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path.data(), static_cast<int>(length), result.data(), bytes, nullptr, nullptr);
    return result;
}
unsigned long long Marker(ID3D12Object* object, const GUID& key) {
    unsigned long long value = 0; UINT size = sizeof(value);
    return object && SUCCEEDED(object->GetPrivateData(key, &size, &value)) ? value : 0;
}
unsigned long long ResourceMarker(ID3D12Object* resource) {
    auto id=Marker(resource,resource_key);
    if(!id) {
        id=++resource_counter;
        const auto tagged=resource->SetPrivateData(resource_key,sizeof(id),&id);
        if(FAILED(tagged)){Write("observer_error",",\"operation\":\"resource marker\",\"hresult\":"+std::to_string(tagged));return 0;}
    }
    return id;
}
template<class Value> void Parameter(std::ostringstream& row, const ngx_abi::Parameters* params, const char* name) {
    Value value{}; const auto result = params->Get(name, &value);
    row << ",\"" << name << "\":{\"result\":" << static_cast<unsigned>(result) << ",\"value\":";
    if (ngx_abi::Succeeded(result)) row << value; else row << "null";
    row << '}';
}
void Resource(std::ostringstream& row, const ngx_abi::Parameters* params, const char* name) {
    ID3D12Resource* resource = nullptr; const auto result = params->Get(name, &resource);
    row << ",\"" << name << "\":{\"result\":" << static_cast<unsigned>(result) << ",\"pointer\":" << Pointer(resource);
    if (ngx_abi::Succeeded(result) && resource) {
        const auto id = ResourceMarker(resource);
        const auto desc = resource->GetDesc();
        row << ",\"id\":" << id << ",\"width\":" << desc.Width << ",\"height\":" << desc.Height
            << ",\"format\":" << desc.Format << ",\"dimension\":" << desc.Dimension
            << ",\"flags\":" << desc.Flags << ",\"mips\":" << desc.MipLevels << ",\"samples\":" << desc.SampleDesc.Count;
    }
    row << '}';
}
void Resource11(std::ostringstream& row,const ngx_abi::Parameters* params,const char* name) {
    ID3D11Resource* resource=nullptr; const auto result=params->Get(name,&resource);
    row<<",\""<<name<<"\":{\"result\":"<<static_cast<unsigned>(result)<<",\"pointer\":"<<Pointer(resource);
    if(ngx_abi::Succeeded(result) && resource) {
        unsigned long long id=0; UINT size=sizeof(id); resource->GetPrivateData(resource_key,&size,&id);
        if(!id) { id=++resource_counter; const auto tagged=resource->SetPrivateData(resource_key,sizeof(id),&id); if(FAILED(tagged)) { Write("observer_error",",\"operation\":\"D3D11 resource marker\",\"hresult\":"+std::to_string(tagged)); id=0; } }
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        if(SUCCEEDED(resource->QueryInterface(IID_PPV_ARGS(&texture)))) {
            D3D11_TEXTURE2D_DESC desc{}; texture->GetDesc(&desc);
            row<<",\"id\":"<<id<<",\"width\":"<<desc.Width<<",\"height\":"<<desc.Height<<",\"format\":"<<desc.Format<<",\"mips\":"<<desc.MipLevels<<",\"array\":"<<desc.ArraySize<<",\"samples\":"<<desc.SampleDesc.Count;
        }
    }
    row<<'}';
}
std::string Params(const ngx_abi::Parameters* params, bool resources,bool source11=false) {
    if (!params) return ",\"parameters\":null";
    std::ostringstream row;
    row << std::setprecision(std::numeric_limits<float>::max_digits10);
    row << ",\"parameters\":{\"pointer\":" << Pointer(params);
    for (const char* key : {"Width", "Height", "OutWidth", "OutHeight", "DLSS.Render.Subrect.Dimensions.Width", "DLSS.Render.Subrect.Dimensions.Height",
        "DLSS.Input.Color.Subrect.Base.X", "DLSS.Input.Color.Subrect.Base.Y", "DLSS.Input.Depth.Subrect.Base.X", "DLSS.Input.Depth.Subrect.Base.Y",
        "DLSS.Input.MV.Subrect.Base.X", "DLSS.Input.MV.Subrect.Base.Y", "DLSS.Output.Subrect.Base.X", "DLSS.Output.Subrect.Base.Y"}) Parameter<unsigned>(row, params, key);
    for (const char* key : {"PerfQualityValue", "DLSS.Feature.Create.Flags", "Reset"}) Parameter<int>(row, params, key);
    for (const char* key : {"Jitter.Offset.X", "Jitter.Offset.Y", "MV.Scale.X", "MV.Scale.Y", "DLSS.Pre.Exposure", "DLSS.Exposure.Scale", "Sharpness"}) Parameter<float>(row, params, key);
    if (resources) for (const char* key : {"Color", "Depth", "MotionVectors", "Output", "ExposureTexture"}) { if(source11)Resource11(row,params,key); else Resource(row,params,key); }
    row << '}'; return row.str();
}
std::string ParameterValue(const ngx_parameters::Value& value) {
    // NGX also permits byte-coded legacy names. Hex preserves them losslessly.
    return "{\"name_bytes\":\""+ngx_parameters::NameBytes(value.name)+"\",\"type\":\""+ngx_parameters::KindName(value.kind)+"\",\"bits\":"+std::to_string(value.bits)+",\"order\":"+std::to_string(value.order)+"}";
}
std::string ParameterMetadata(ngx_abi::Parameters* object,const ngx_parameters::Snapshot& state) {
    return ",\"object\":"+Pointer(object)+",\"id\":"+std::to_string(state.id)+",\"from_factory\":"+(state.from_factory?"true":"false")+",\"prepopulated\":"+(state.prepopulated?"true":"false")+",\"resets\":"+std::to_string(state.resets)+",\"sets\":"+std::to_string(state.sets);
}
void ParameterEvent(const char* event,ngx_abi::Parameters* object,const ngx_parameters::Snapshot& state,const ngx_parameters::Value* value) {
    if(!twmn_diagnostics::ShouldWrite(event)) return;
    auto fields=ParameterMetadata(object,state); if(value) fields+=",\"value\":"+ParameterValue(*value); Write(event,fields);
}
void ParameterSnapshot(ngx_abi::Parameters* object,const char* phase,unsigned long long evaluation=0) {
    if(!object) return;
    ngx_parameters::Attach(object,false,true);
    if(!twmn_diagnostics::Detailed()) return;
    const auto captured=ngx_parameters::Capture(object);
    auto fields=ParameterMetadata(object,captured)+",\"phase\":\""+phase+"\",\"evaluation\":"+std::to_string(evaluation)+",\"values\":[";
    for(size_t i=0;i<captured.values.size();++i) { if(i) fields+=','; fields+=ParameterValue(captured.values[i]); }
    Write("parameter_snapshot",fields+"]");
}
ngx_abi::Result ObserveFactory(ParameterFactory original,ngx_abi::Parameters** output,bool prepopulated,const char* factory) {
    const auto result=original(output);
    if(!ngx_abi::Failed(result) && output && *output) {
        ngx_parameters::Attach(*output,true,prepopulated);
        Write("parameter_factory",ParameterMetadata(*output,ngx_parameters::Capture(*output))+",\"factory\":\""+factory+"\"");
    }
    return result;
}
ngx_abi::Result __cdecl ObserveDestroyParameters(ngx_abi::Parameters* object) {
    ngx_parameters::Detach(object); return ngx_source_entry::Original<ParameterDestroy>()(object);
}
// The source lifecycle lock serializes these transitions. Both successful
// activation and release change the actual final-frame consumer, not history.
void NativeFeatureLifetime(bool acquired) {
    auto& count=twmn_source_fg::Get().native_features;
    if(count.load(std::memory_order_relaxed)==(acquired?0u:1u))
        twinmeleon::downstream_replay::presentation_boundary_changed();
    if(acquired)count.fetch_add(1,std::memory_order_release);else count.fetch_sub(1,std::memory_order_release);
}
template<class Context,class Function>
ngx_abi::Result CreateObserved(Function original,Context* list,ngx_abi::Feature feature,ngx_abi::Parameters* params,ngx_abi::Handle** handle) {
    std::unique_lock lifecycle_lock(ngx_source::lifecycle_mutex);
    const bool source_replay=ngx_parameters::ReplayedAtSource(feature);
    if(source_replay)ParameterSnapshot(params,"create");
    FeatureParameters captured{feature,source_replay && params?ngx_parameters::CreationInputs(feature,ngx_parameters::Capture(params,ngx_parameters::CaptureScope::source_replay)):ngx_parameters::Snapshot{},0,{}};
    for(const auto& value:captured.creation.values) if((value.kind==ngx_parameters::Kind::d3d12 || value.kind==ngx_parameters::Kind::d3d11) && value.bits && value.name!="Scratch") captured.resources.emplace_back(reinterpret_cast<IUnknown*>(value.bits));
    unsigned long long marker=0;
    if constexpr(std::is_same_v<Context,ID3D12GraphicsCommandList>)marker=Marker(list,list_key);
    Write("create_begin", ",\"list\":" + std::to_string(marker) + ",\"list_argument\":" + Pointer(list) + ",\"feature\":" + std::to_string(feature) + Params(params, false));
    const auto native_tick=GetTickCount64();
    // Cached model exports can predate the source resolver hook. Discover them
    // at feature creation, rather than infer startup history from a late hook.
    ngx_model_arguments::Discover(ngx_source_entry::original_resolve);
    // Keep the application's public COM facade, including its GetDevice identity.
    if constexpr(std::is_same_v<Context,ID3D12GraphicsCommandList>)ngx_host::ReportGraphicsIdentity(list,"game_ngx_create");
    if(!source_replay){
        NativeFeatureLifetime(true);lifecycle_lock.unlock();
    }
    const auto result = [&]{
        const twinmeleon::downstream_replay::native_evaluation_scope native_recording;
        return original(list, feature, params, handle);
    }();
    if(!source_replay){lifecycle_lock.lock();if(ngx_abi::Failed(result) || !handle || !*handle)NativeFeatureLifetime(false);}
    if(!ngx_abi::Failed(result) && handle && *handle) {
        captured.id=++next_feature_id;
        if(source_replay)captured.lifetime=ngx_source::feature_lifetimes.Create(captured.id);
        feature_parameters[ngx_source_entry::FeatureKey(*handle)]=std::move(captured);
    }
    if(normal_startup)Write("source_feature_created",",\"feature\":"+std::to_string(feature)+",\"feature_id\":"+std::to_string(!ngx_abi::Failed(result) && handle && *handle?next_feature_id:0)+",\"handle\":"+Pointer(handle?*handle:nullptr)+",\"source_api\":"+std::to_string(std::is_same_v<Context,ID3D11DeviceContext>?11:12)+",\"elapsed_ms\":"+std::to_string(GetTickCount64()-native_tick)+",\"result\":"+std::to_string(result));
    Write("create_end", ",\"result\":" + std::to_string(static_cast<unsigned>(result)) + ",\"handle\":" + Pointer(handle ? *handle : nullptr));
    return result;
}
ngx_abi::Result __cdecl ObserveCreate(ID3D12GraphicsCommandList* list,ngx_abi::Feature feature,ngx_abi::Parameters* params,ngx_abi::Handle** handle) { return CreateObserved(ngx_source_entry::Original<Create>(),list,feature,params,handle); }
ngx_abi::Result __cdecl ObserveCreate11(ID3D11DeviceContext* context,ngx_abi::Feature feature,ngx_abi::Parameters* params,ngx_abi::Handle** handle) { return CreateObserved(ngx_source_entry::Original<ngx_abi::CreateFeature11>(),context,feature,params,handle); }
bool ObserveFeatureEvaluation(const ngx_abi::Handle* handle,unsigned api) {
    game_ngx_calls.fetch_add(1,std::memory_order_relaxed);
    const auto key=ngx_source_entry::FeatureKey(handle);
    const auto found=feature_parameters.find(key);
    if(found==feature_parameters.end()) {
        ++source_calls;
        ngx_source::observed_input_stages|=1u<<ngx_host::ngx_stage;
        static decltype(feature_parameters)::key_type previous{};
        if(key!=previous) {
            previous=key;
            Write("source_feature_untracked",",\"handle\":"+Pointer(handle)+",\"source_api\":"+std::to_string(api)+",\"source_calls\":"+std::to_string(source_calls.load()));
        }
        return true;
    }
    const bool source_replay=ngx_parameters::ReplayedAtSource(found->second.feature);
    if(source_replay){++source_calls;ngx_source::observed_input_stages|=1u<<ngx_host::ngx_stage;}
    if(found->second.evaluated)return source_replay;
    found->second.evaluated=true;
    Write("source_feature_evaluated",",\"feature_id\":"+std::to_string(found->second.id)+",\"feature\":"+std::to_string(found->second.feature)+",\"source_replay\":"+(source_replay?"true":"false")+",\"handle\":"+Pointer(handle)+",\"source_api\":"+std::to_string(api)+",\"source_calls\":"+std::to_string(source_calls.load())+",\"master_enabled\":"+(ui_enabled?"true":"false"));
    return source_replay;
}
const std::string& LaneError(unsigned slot) {
    const auto& selected=pending_session?*pending_session:ngx_managed::selection;
    const auto index=selected.Index(slot);
    if(index>=0 && !selected.lanes[index].entry_error.empty())return selected.lanes[index].entry_error;
    return lane_errors[slot];
}
void ReportLaneConfigurationFailure(const ngx_environment::LaneConfigurationError& error) {
    WriteRecord("lane_configuration_failed",",\"lane\":"+std::to_string(error.slot)+",\"environment\":"+JsonString(error.id)+
        ",\"path\":"+JsonString(input_probe::Utf8(error.path.native()))+",\"detail\":"+JsonString(error.what()),true);
    reshade::log::message(reshade::log::level::error,error.what());
}
void HostLaneFailed(unsigned lane,const std::string& detail) {
    lane_errors[lane]=detail;failed_lane_retirement|=1u<<lane;
    ngx_source::input_contracts[lane]={0,false};
    ngx_source::startup.progress.ResetLane(lane,{0,false});
    Write("host_lane_failed",",\"lane\":"+std::to_string(lane)+",\"detail\":"+JsonString(detail)+",\"peer_continues\":true");
    reshade::log::message(reshade::log::level::error,detail.c_str());
    const auto name=L"Local\\Twinmeleon.ReShade."+std::to_wstring(GetCurrentProcessId())+L".ShowPanel";
    if(const auto event=OpenEventW(EVENT_MODIFY_STATE,FALSE,name.c_str())){SetEvent(event);CloseHandle(event);}
}
void HostFailed(const char* operation,const ngx_host::HostFailure& error) {
    if(normal_startup && error.lane<2 && ngx_source::session){ngx_source::session->FailLane(error.lane,error.what());return;}
    normal_error=error.what();processing_failed=true;
    ngx_source::enabled=ngx_source::replace_evaluation=ngx_source::native_ui=false;
    ngx_source::frames.clear();ngx_source::Finish();
    pending_session.reset();failed_session_retirement=true;
    Write("observer_error",",\"operation\":"+JsonString(operation)+",\"detail\":"+JsonString(normal_error));
    reshade::log::message(reshade::log::level::error,normal_error.c_str());
    // Use the existing product-panel event. A modal dialog on the render thread
    // blocks the game's own watchdog; the retained error is shown in every tab.
    const auto name=L"Local\\Twinmeleon.ReShade."+std::to_wstring(GetCurrentProcessId())+L".ShowPanel";
    if(const auto event=OpenEventW(EVENT_MODIFY_STATE,FALSE,name.c_str())) {SetEvent(event);CloseHandle(event);}
    Write("host_session_failed",",\"native_pipeline_continues\":true,\"modal_dialog\":false");
}
ngx_abi::Result __cdecl ObserveEvaluate11(ID3D11DeviceContext* context,const ngx_abi::Handle* handle,ngx_abi::Parameters* params,ngx_abi::Progress callback) {
    std::scoped_lock lifecycle_lock(ngx_source::lifecycle_mutex);
    if(close_requested)return ngx_source_entry::Original<ngx_abi::EvaluateFeature11>()(context,handle,params,callback);
    if(ngx_source::source_api_runtime.empty())if(const auto driver=GetModuleHandleW(L"_nvngx.dll"))ngx_source::source_api_runtime=ModulePath(driver);
    if(!ObserveFeatureEvaluation(handle,11) || (normal_startup && !ui_enabled))
        return ngx_source_entry::Original<ngx_abi::EvaluateFeature11>()(context,handle,params,callback);
    const auto evaluation=++evaluations;
    ngx_pixels::TrackHistory(evaluation);
    ngx_pixels::BeginCapture(params,ngx_source::session && ngx_source::session->PixelNgxReady(),evaluation);
    if(CaptureActive(evaluation)) {
        ParameterSnapshot(params,"evaluate",evaluation);
        if(twmn_diagnostics::Detailed()) Write("evaluate_begin",",\"source_api\":\"D3D11\",\"evaluation\":"+std::to_string(evaluation)+",\"handle\":"+Pointer(handle)+",\"context\":"+Pointer(context)+",\"context_type\":"+std::to_string(context->GetType())+Params(params,true,true));
    }
    bool delegated=false,native_called=false; auto result=ngx_abi::invalid_parameter;
    const auto native_evaluate=[&] {
        native_called=true;
        result=ngx_source_entry::Original<ngx_abi::EvaluateFeature11>()(context,handle,params,callback);
        if(ngx_abi::Failed(result) || (twmn_diagnostics::Detailed() && CaptureActive(evaluation)))WriteRecord("native_evaluate",",\"evaluation\":"+std::to_string(evaluation)+",\"result\":"+std::to_string(result),ngx_abi::Failed(result));
        return result;
    };
    if(ngx_source::enabled && CaptureActive(evaluation) && !processing_failed) {
        try {
            if(!ngx_source11::bridge) { ID3D11Resource* color=nullptr;ngx_host::NgxCheck(params->Get("Color",&color),"DX11 source device anchor");if(!color)throw std::runtime_error("DX11 source device anchor is null");ngx_source11::bridge=std::make_unique<ngx_source11::Bridge>(context,color); }
            const auto& created=feature_parameters.at(ngx_source_entry::FeatureKey(handle));
            result=ngx_source11::bridge->Evaluate(context,evaluation,params,created.feature,created.id,created.lifetime,created.creation,ngx_parameters::Capture(params,ngx_parameters::CaptureScope::source_replay),native_evaluate);
            delegated=ngx_source::replace_evaluation && !ngx_abi::Failed(result);
        } catch(const ngx_host::HostFailure& error) { if(normal_startup)HostFailed("DX11 GPU handoff",error);else throw; }
        catch(const std::runtime_error& error) { Write("observer_error",",\"operation\":\"DX11 GPU handoff\",\"detail\":"+JsonString(error.what())); throw; }
    }
    if(!native_called)result=native_evaluate();
    if(ngx_abi::Failed(result) || (twmn_diagnostics::Detailed() && CaptureActive(evaluation)))WriteRecord("evaluate_end",",\"evaluation\":"+std::to_string(evaluation)+",\"result\":"+std::to_string(result)+",\"native_evaluation\":true,\"host_output\":"+(delegated?"true":"false"),ngx_abi::Failed(result));
    return result;
}
ngx_abi::Result __cdecl ObserveEvaluate(ID3D12GraphicsCommandList* list, const ngx_abi::Handle* handle, ngx_abi::Parameters* params, ngx_abi::Progress callback) {
    std::unique_lock lifecycle_lock(ngx_source::lifecycle_mutex);
    auto* native_context=list;
    if(close_requested){
        static bool closing_reported=false;
        if(!closing_reported){closing_reported=true;Write("source_ngx_native_context",",\"operation\":\"EvaluateFeature\",\"phase\":\"closing\",\"incoming\":"+Pointer(list)+",\"native\":"+Pointer(native_context));}
        return ngx_source_entry::Original<Evaluate>()(native_context,handle,params,callback);
    }
    if(ngx_source::source_api_runtime.empty())if(const auto driver=GetModuleHandleW(L"_nvngx.dll"))ngx_source::source_api_runtime=ModulePath(driver);
    if(!ObserveFeatureEvaluation(handle,12) || (normal_startup && !ui_enabled)) {
        lifecycle_lock.unlock();
        const twinmeleon::downstream_replay::native_evaluation_scope native_evaluation;
        return ngx_source_entry::Original<Evaluate>()(native_context,handle,params,callback);
    }
    if(warmup_ms && !warmup_complete) {
        const auto now=GetTickCount64(); unsigned long long unset=0;
        if(first_evaluate_tick.compare_exchange_strong(unset,now)) Write("warmup_begin",",\"duration_ms\":"+std::to_string(warmup_ms));
        const auto elapsed=now-first_evaluate_tick.load();
        if(elapsed<warmup_ms) return ngx_source_entry::Original<Evaluate>()(native_context,handle,params,callback);
        if(!warmup_complete.exchange(true)) Write("warmup_end",",\"elapsed_ms\":"+std::to_string(elapsed)+",\"source_calls\":"+std::to_string(source_calls.load()));
    }
    const auto evaluation = ++evaluations;
    twmn_audience_fg::ObserveNgxInputs(evaluation,params);
    ngx_pixels::TrackHistory(evaluation);
    ngx_pixels::BeginCapture(params,ngx_source::session && ngx_source::session->PixelNgxReady(),evaluation);
    if(CaptureActive(evaluation)) ParameterSnapshot(params,"evaluate",evaluation);
    if (CaptureActive(evaluation)) {
        const auto id = Marker(list, list_key); unsigned long long reset = 0;
        if(twmn_diagnostics::Detailed()) { std::scoped_lock lock(state_mutex); auto& state = lists[id]; reset = state.reset; ++state.evaluates; }
        if(twmn_diagnostics::Detailed()) Write("evaluate_begin", ",\"evaluation\":" + std::to_string(evaluation) + ",\"list\":" + std::to_string(id) + ",\"reset\":" + std::to_string(reset)
            + ",\"list_argument\":" + Pointer(list) + ",\"handle\":" + Pointer(handle) + Params(params, true));
    }
    std::shared_ptr<continuation::State> host_state;
    std::shared_ptr<continuation::State> recording_state;
    size_t input_segment=0;
    if (continuation::enabled && (!normal_startup || ngx_source::enabled) && CaptureActive(evaluation) && !processing_failed) {
        try {
            const auto source=reinterpret_cast<ID3D12GraphicsCommandList*>(Marker(list,list_key));
            const auto state=continuation::Find(source);
            if(twmn_diagnostics::Detailed()) for(const char* name:{"Color","Depth","MotionVectors","Output"}) {
                ID3D12Resource* input=nullptr; params->Get(name,&input);
                auto found=state->resources.find({input,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES});
                Write("input_state",",\"evaluation\":"+std::to_string(evaluation)+",\"name\":"+JsonString(name)+",\"known\":"+(found==state->resources.end()?"false":"true")+",\"state\":"+(found==state->resources.end()?"null":std::to_string(found->second.state)));
            }
            continuation::Split(source,evaluation);
            if(!continuation::route_only) {
                recording_state=state;
                unsigned i=0;
                for(const char* name:{"Color","Depth","MotionVectors","Output"}) { ID3D12Resource* input=nullptr; params->Get(name,&input); state->segments.back().inputs[i++]=input; }
                if(ngx_source::enabled) {
                    const auto& creation=feature_parameters.at(ngx_source_entry::FeatureKey(handle));
                    std::array<ID3D12Resource*,4> primary; for(unsigned j=0;j<primary.size();++j) primary[j]=state->segments.back().inputs[j].Get();
                    const auto evaluation_state=ngx_parameters::Capture(params,ngx_parameters::CaptureScope::source_replay);
                    std::vector<ID3D12Resource*> observed_resources;
                    // Split moved the prefix into the segment; the current map is empty.
                    for(const auto& value:state->segments.back().prefix_states) observed_resources.push_back(value.resource.Get());
                    ngx_source::frames[evaluation]=ngx_source::PrepareFrame(creation.feature,creation.id,creation.creation,evaluation_state,primary,observed_resources,params);
                    ngx_source::frames[evaluation].feature_lease=creation.lifetime;
                    if(twmn_audience_fg::Requested()) {
                        const auto constants=twmn_audience_fg::ReadCurrentConstants();
                        ngx_source::frames[evaluation].audience_constants=constants.values;
                        ngx_source::frames[evaluation].audience_constants_serial=constants.serial;
                        if(!twmn_audience_fg::native_api) {
                            using namespace ngx_source_entry;auto& api=twmn_audience_fg::native_api;const auto module=current->module;
                            api.parameters=Direct<ngx_abi::ParameterFactory>(module,12,Operation::capability);
                            api.destroy=Direct<ngx_abi::DestroyParameters>(module,12,Operation::destroy);
                            api.create=Direct<ngx_abi::CreateFeature>(module,12,Operation::create);
                            api.evaluate=Direct<ngx_abi::EvaluateFeature>(module,12,Operation::evaluate);
                            api.release=Direct<ngx_abi::ReleaseFeature>(module,12,Operation::release);
                        }
                    }
                    if(reshade_source::IndependentSceneEnabled()) {
                        ngx_source::frames[evaluation].independent_layout=true;
                        ngx_source::frames[evaluation].independent_bootstrap=!ngx_source::session || !ngx_source::session->independent_scene_ready;
                    }
                    ngx_pixels::ParameterEvidence(params,ngx_source::frames[evaluation].frame.evaluation,evaluation,false,ngx_pixels::Selected(evaluation));
                    if(ngx_source::replace_evaluation) { host_state=state; input_segment=state->segments.size()-1; state->segments.back().capture_inputs=true; }
                }
            }
        }
        catch(const std::runtime_error& error) {
            ReportSourceFailure("split recording",error);
        }
    }
    const auto native_tick=GetTickCount64();
    ngx_model_arguments::Scope model_scope;
    ngx_model_arguments::context={evaluation,0,ngx_pixels::Selected(evaluation) && ngx_source::session && ngx_source::session->PixelNgxReady(),false};
    std::optional<continuation::NativeRecording> recording;
    if(recording_state){recording.emplace(recording_state);native_context=recording->Get();}
    const auto result=[&] {
        const twinmeleon::downstream_replay::native_evaluation_scope native_evaluation;
        return ngx_source_entry::Original<Evaluate>()(native_context,handle,params,callback);
    }();
    if(recording)recording->Finish();
    if(!ngx_abi::Failed(result) && twinmeleon::downstream_replay::enabled() &&
       (!twinmeleon::downstream_replay::publishing() || (ngx_source::session && ngx_source::session->has_completed &&
        (ngx_source::audience_enabled || reshade_source::IndependentSceneEnabled())))) {
        ID3D12Resource *output=nullptr;
        if(!ngx_abi::Failed(params->Get("Output",&output)) && output) {
            std::optional<D3D12_RESOURCE_STATES> output_state;
            // The existing source registry also records resource creation and
            // prior submitted state; a resource need not transition this frame.
            for(const auto& item:continuation::States(output))
                if(item.subresource==0 || (item.subresource==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES && !output_state))
                    output_state=item.state;
            if(recording_state) {
                // The game may have transitioned Output in the prefix before
                // NGX. Absence of a later NGX transition preserves that state.
                for(const auto& segment:recording_state->segments)for(const auto& item:segment.prefix_states)
                    if(item.resource.Get()==output && (item.subresource==0 || item.subresource==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES))
                        output_state=item.state;
                for(const auto& [key,item]:recording_state->resources)
                    if(item.resource.Get()==output && (key.second==0 || key.second==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES))
                        output_state=item.state;
            }
            twinmeleon::downstream_replay::seed(native_context,output,evaluation,output_state?&*output_state:nullptr);
        }
    }
    if (auto* recorder=twinmeleon::active_recorder.load(std::memory_order_acquire);
        recorder && recorder->is_recording_interface(native_context)) {
        ID3D12Resource* output=nullptr;
        const auto output_result=params->Get("Output",&output);
        recorder->record_ngx_output(output,evaluation,
            ngx_abi::Failed(result)?static_cast<std::uint64_t>(result):static_cast<std::uint64_t>(output_result));
    }
    if(normal_startup && source_calls.load()==1)Write("source_first_native_evaluate",",\"evaluation\":"+std::to_string(evaluation)+",\"elapsed_ms\":"+std::to_string(GetTickCount64()-native_tick)+",\"result\":"+std::to_string(result));
    if(ngx_abi::Failed(result) || (twmn_diagnostics::Detailed() && CaptureActive(evaluation)))WriteRecord("native_evaluate",",\"evaluation\":"+std::to_string(evaluation)+",\"result\":"+std::to_string(result),ngx_abi::Failed(result));
    bool delegated=false;
    if(host_state) {
        if(!ngx_abi::Failed(result)) {
            try {
                // Native NGX records into the first continuation. The next boundary
                // follows those GPU commands and precedes the game's downstream work.
                const auto inputs=host_state->segments[input_segment].inputs;
                continuation::Split(host_state->source.Get(),evaluation);
                host_state->segments.back().inputs=inputs;
                delegated=true;
            } catch(const std::runtime_error& error) { ReportSourceFailure("native output boundary",error); }
        }
        if(!delegated) { host_state->segments[input_segment].inputs={}; ngx_source::frames.erase(evaluation); }
    }
    if(ngx_abi::Failed(result) || (twmn_diagnostics::Detailed() && CaptureActive(evaluation))) WriteRecord("evaluate_end", ",\"evaluation\":" + std::to_string(evaluation) + ",\"result\":" + std::to_string(static_cast<unsigned>(result))+",\"native_evaluation\":true,\"host_output\":"+(delegated?"true":"false"),ngx_abi::Failed(result));
    return result;
}
ngx_abi::Result __cdecl ObserveRelease(ngx_abi::Handle* handle) {
    std::unique_lock lifecycle_lock(ngx_source::lifecycle_mutex);
    const auto key=ngx_source_entry::FeatureKey(handle);
    const auto found=feature_parameters.find(key);
    const auto id=found==feature_parameters.end()?0:found->second.id;
    const bool native=found!=feature_parameters.end() && !ngx_parameters::ReplayedAtSource(found->second.feature);
    if(twmn_audience_fg::Requested() && !native)twmn_audience_fg::ResetPipeline();
    if(native)lifecycle_lock.unlock();
    const auto result = [&]{
        const twinmeleon::downstream_replay::native_evaluation_scope native_recording;
        return ngx_source_entry::Original<Release>()(handle);
    }();
    if(native)lifecycle_lock.lock();
    if(!ngx_abi::Failed(result)) {feature_parameters.erase(key);if(native)NativeFeatureLifetime(false);}
    Write("source_feature_released",",\"feature_id\":"+std::to_string(id)+",\"handle\":"+Pointer(handle)+",\"result\":"+std::to_string(result)+",\"source_calls\":"+std::to_string(source_calls.load())+",\"active_features\":"+std::to_string(feature_parameters.size()));
    Write("release", ",\"handle\":" + Pointer(handle) + ",\"result\":" + std::to_string(static_cast<unsigned>(result)));
    return result;
}
bool HookStatus(MH_STATUS status, const char* operation) {
    if (status == MH_OK) return true;
    Write("observer_error", ",\"operation\":" + JsonString(operation) + ",\"status\":" + JsonString(MH_StatusToString(status)));
    processing_failed = true;
    return false;
}
bool InitializeHooks(const char* operation) {
    if(ngx_source_validation::Enabled())ngx_command_tape::capture_origin=+[](){return ngx_resource_audit::Stack(24);};
    ngx_command_tape::failure_origin=+[](){return ngx_resource_audit::Stack(24);};
    twinmeleon::downstream_replay::command_capture_reset.store(continuation::CaptureReset,std::memory_order_release);
    twinmeleon::downstream_replay::submitted_state_resolver.store(continuation::ResolveSubmittedState,std::memory_order_release);
    twinmeleon::downstream_replay::uniform_submitted_state_resolver.store(continuation::ResolveUniformSubmittedState,std::memory_order_release);
    if(minhook_initialized)return true;
    const auto status=MH_Initialize();
    if(!HookStatus(status==MH_ERROR_ALREADY_INITIALIZED?MH_OK:status,operation))return false;
    minhook_initialized=true;
    return true;
}
void LogicalPresent(HWND,ID3D12CommandQueue*,ID3D12Resource*,std::uint64_t);
void PublishOverlayFrame(reshade::api::effect_runtime*);
twinmeleon::ui::comparison_output_status OutputStatusLocked();
D3D12_RESOURCE_DESC PresentationDescription(ID3D12CommandQueue*);
#include "source_entry_observer.hpp"
void ConfigureNormalStartup() {
    if(normal_startup && !twinmeleon::logging::Configured())
        twinmeleon::logging::Configure(twinmeleon::logging::DefaultDirectory(addon_module),"game",0,[](const char* message){reshade::log::message(reshade::log::level::error,message);});
    if(!normal_startup || normal_configuration_attempted) return;
    manual=true;
    capture_evaluations=ngx_source::target_frames=std::numeric_limits<unsigned>::max();
    // These are process-lifetime services, not properties of a valid plugin
    // selection. An incomplete installation may fail validation below; a later
    // explicit Apply must still have the normal host lifecycle and observations.
    continuation::enabled=continuation::separate_submit=true;
    ngx_source::deadline=0;
    ngx_source::presentation_description=&PresentationDescription;
    ngx_source::start_managed=&ngx_managed::Start; ngx_source::stop_managed=&ngx_managed::Stop;
    ngx_source::report_lane_failure=&HostLaneFailed;
    ngx_source::managed_lane_starter=&ngx_managed::Starter;
    ngx_source::retire_lane_ui=+[](unsigned lane){ngx_source::ui_presenter.ResetLane(lane);};
    ngx_source::start_managed_lane=&ngx_managed::StartLane;ngx_source::stop_managed_lane=&ngx_managed::StopLane;
    capture_start_tick=GetTickCount64(); QueryPerformanceFrequency(&qpc_frequency);
    snapshot_requested=GetEnvironmentVariableW(L"TWINMELEON_NGX_SNAPSHOT",nullptr,0)>1;
    wchar_t snapshotTime[24]{};if(GetEnvironmentVariableW(L"TWINMELEON_NGX_SNAPSHOT_AFTER_MS",snapshotTime,24))snapshot_after_ms=std::wcstoull(snapshotTime,nullptr,10);
    // Do not retry a bad saved selection every time another device appears.
    // The panel's explicit Apply owns validation and recovery after installation.
    normal_configuration_attempted=true;
    std::vector<wchar_t> path(32768);
    normal_session_path=twinmeleon::installation::session_path(addon_module);
    if(!std::filesystem::exists(normal_session_path)) {
        ngx_source::lane_count=0;
        reshade::log::message(reshade::log::level::info,"Twinmeleon: no session configured; original rendering remains active.");
        return;
    }
    ngx_environment::ReadSession(normal_session_path,ngx_managed::selection,&ReportLaneConfigurationFailure);
    saved_selection=ngx_managed::selection;
    twinmeleon::installation::current().check(addon_module);
    const auto startup_key=twinmeleon::unblocked_key_query();
    const bool skip_auto_load=startup_key && (startup_key(VK_CONTROL)&0x8000) && (startup_key(VK_MENU)&0x8000);
    if(skip_auto_load) ngx_managed::selection.lanes.clear();
    ngx_managed::normal_logging=true;
    ngx_managed::log_directory=ngx_managed::selection.workspace/L"logs";
    Write("diagnostic_session",",\"pid\":"+std::to_string(GetCurrentProcessId())+",\"game\":"+JsonString(ModulePath(GetModuleHandleW(nullptr)))+",\"addon\":"+JsonString(ModulePath(addon_module))+",\"config\":"+JsonString(input_probe::Utf8(normal_session_path.native()))+",\"log_directory\":"+JsonString(input_probe::Utf8(ngx_managed::log_directory.native()))+",\"detailed_trace\":"+(twmn_diagnostics::Detailed()?"true":"false")+",\"effect_verified\":false");
    reshade::log::message(reshade::log::level::info,("Twinmeleon plugin diagnostics: "+input_probe::Utf8(ngx_managed::log_directory.native())).c_str());
    if(ngx_managed::selection.lanes.size()==1){std::scoped_lock display_lock(ngx_source::display_mutex);ngx_source::display.pair=ngx_managed::selection.lanes[0].slot+1;}
    ngx_environment::ValidateRuntime(ngx_managed::selection,&ReportLaneConfigurationFailure);
    // Configuration is read during device initialization; helpers start only
    // after the selected native input boundary creates its shared resources.
    ngx_managed::ConfigureInputs();
    ngx_source::replace_evaluation=ngx_source::lane_count>0;
    ngx_source::native_ui=ngx_source::lane_count>0;
    ngx_source::asynchronous_startup=ngx_managed::selection.AsynchronousStartup(ngx_pixels::Config().synchronous_startup);ngx_source::startup.Reset();
    Write("session_startup_policy",",\"synchronous\":"+std::string(ngx_source::asynchronous_startup?"false":"true")+",\"source\":\"game_startup\"");
    if(!ngx_pixels::Config().directory.empty())Write("pixel_startup_policy",",\"synchronous\":"+(ngx_source::asynchronous_startup?std::string("false"):std::string("true"))+",\"natural_reset\":true");
    ngx_source::ui_top=ngx_source::input_contracts[1].stages?1:0;
    Write("start",",\"pid\":"+std::to_string(GetCurrentProcessId())+",\"capture_evaluations\":"+std::to_string(capture_evaluations)+",\"manual\":true,\"normal_startup\":true,\"qpc_frequency\":"+std::to_string(qpc_frequency.QuadPart)+",\"warmup_ms\":0,\"snapshot_after_ms\":"+std::to_string(snapshot_after_ms)+",\"capture_start_tick\":"+std::to_string(capture_start_tick)+",\"split_enabled\":"+(ngx_source::enabled?"true":"false")+",\"separate_submit\":"+(ngx_source::enabled?"true":"false")+",\"input_snapshot\":"+(ngx_source::enabled?"true":"false")+",\"host_output\":"+(ngx_source::replace_evaluation?"true":"false")+",\"snapshot_requested\":"+(snapshot_requested?"true":"false"));
    Write("session_selected",",\"config\":"+JsonString(input_probe::Utf8(normal_session_path.native()))+",\"workspace\":"+JsonString(input_probe::Utf8(ngx_managed::selection.workspace.native()))+",\"lane_count\":"+std::to_string(ngx_source::lane_count));
    const bool ngx_required=std::any_of(ngx_managed::selection.lanes.begin(),ngx_managed::selection.lanes.end(),[](const auto& lane){return lane.entry_error.empty() && !lane.LateInput() && !lane.JointInput();});
    Write("source_contract",",\"input_interface\":\""+std::string(ngx_source::staged_transport?"NGX+ReShade":ngx_source::late_input?"ReShade":"NGX")+"\",\"per_lane_inputs\":true,\"source_ngx_required\":"+(ngx_required?"true":"false")+",\"scene_boundaries\":"+(ngx_source::staged_transport?"true":"false")+",\"comparison_stage\":"+(ngx_source::staged_transport?"null":ngx_source::late_input?"1":"0")+",\"result_strategy\":\""+(ngx_source::staged_transport?"source_boundary_outputs":"explicit_stage")+"\"");
    if(skip_auto_load) Write("session_auto_load_skipped",",\"keys\":\"Ctrl+Alt\",\"saved_selection_preserved\":true");
    const auto exercise_length=GetEnvironmentVariableW(L"TWINMELEON_NGX_EXERCISE_SESSION",path.data(),static_cast<DWORD>(path.size()));
    if(exercise_length>=path.size()) throw std::runtime_error("Session exercise path exceeds Win32 range");
    if(exercise_length) {
        const auto fields=ngx_environment::Fields(path.data(),"TwinmeleonSessionExercise");
        const auto count=std::stoul(ngx_environment::Required(fields,"steps"));
        session_exercise.save_selection=fields.contains("saveSelection") && fields.at("saveSelection")=="1";
        if(fields.contains("startGate"))session_exercise.start_gate=ngx_environment::Wide(fields.at("startGate"));
        for(unsigned i=0;i<count;++i) {
            const auto value=ngx_environment::Required(fields,("step"+std::to_string(i)).c_str()); const auto comma=value.find(',');
            if(comma==std::string::npos) throw std::runtime_error("Session exercise requires A,B IDs per step");
            session_exercise.selections.push_back(ngx_environment::Select(ngx_managed::selection.workspace,value.substr(0,comma),value.substr(comma+1),{},ngx_managed::selection.synchronous_startup));
            const auto policy=fields.find("step"+std::to_string(i)+".synchronousStartup");
            if(policy!=fields.end()) {
                if(policy->second!="0" && policy->second!="1")throw std::runtime_error("Session exercise startup policy must be 0 or 1");
                session_exercise.selections.back().synchronous_startup=policy->second=="1";
            }
            for(const auto& entry:session_exercise.selections.back().lanes)
                session_exercise.menu_keys[entry.id]=ngx_diagnostic::MenuKey(ngx_environment::Required(fields,("menuKey."+entry.id).c_str()));
        }
        Write("session_exercise",",\"steps\":"+std::to_string(count)+",\"save_selection\":"+(session_exercise.save_selection?"true":"false")+",\"software_fixture\":true");
        ngx_source::exercise_input=true;
    }
}
void RequestSession(ngx_environment::Session selection,unsigned reload_mask) {
    ngx_environment::ValidateRuntime(selection,&ReportLaneConfigurationFailure); pending_session=std::move(selection);
    // A new explicit selection is the only retry. Never reload a failed session
    // just because another frame or Present arrived.
    const bool retry_session=processing_failed || !normal_error.empty();
    normal_error.clear();processing_failed=false;
    selection_changes=ngx_managed::selection.Changes(*pending_session)|(selection_retiring?selection_changes:0u)|reload_mask;
    if(retry_session)for(const auto& lane:pending_session->lanes)selection_changes|=1u<<lane.slot;
    for(unsigned lane=0;lane<2;++lane)if(!LaneError(lane).empty())selection_changes|=1u<<lane;
    if(selection_changes)twinmeleon::downstream_replay::session_boundary_changed();
    Write("session_requested",",\"lane_count\":"+std::to_string(pending_session->lanes.size())
        +",\"synchronous_startup\":"+(pending_session->AsynchronousStartup(ngx_pixels::Config().synchronous_startup)?"false":"true")
        +",\"synchronous_retirement\":"+(ngx_managed::selection.SynchronousRetirement(*pending_session,ngx_pixels::Config().synchronous_startup)?"true":"false"));
}
void RequestSession(ngx_environment::Session selection){RequestSession(std::move(selection),0);}
void RequestMasterEnabled(bool enabled) {
    Write("master_requested",",\"enabled\":"+std::string(enabled?"true":"false")+",\"retiring\":"+(selection_retiring?"true":"false")+",\"source_calls\":"+std::to_string(source_calls.load()));
    // Master OFF preserves the applied session policy, not unsaved panel edits.
    // Its empty selection must not silently turn synchronous retirement async.
    RequestSession(enabled && saved_selection?*saved_selection:ngx_managed::selection.Unloaded());
    ui_enabled=enabled;
    if(!enabled)ngx_source::ui_presenter.ClearOverlay();
}
const ngx_environment::Session& UserSelectionBaseline() {
    // Master OFF keeps the saved choices in the editor, but no live hosts. An
    // unchanged Apply must neither restart those choices nor turn the master on.
    return !ui_enabled && saved_selection?*saved_selection:ngx_managed::selection;
}
bool SkipUnchangedApply(bool unchanged,bool selection_resolved=true) {
    const bool failed=processing_failed || !normal_error.empty() || !LaneError(0).empty() || !LaneError(1).empty();
    if(!failed && !pending_session && !selection_retiring && unchanged) {
        if(ui_enabled)ngx_environment::usage::Check(ngx_managed::selection);
        Write("session_apply_noop",",\"enabled\":"+std::string(ui_enabled?"true":"false")+",\"selection_resolved\":"+(selection_resolved?"true":"false"));
        return true;
    }
    return false;
}
void ApplyUserSelection(ngx_environment::Session selection,unsigned reload_mask=0) {
    if(!reload_mask && SkipUnchangedApply(UserSelectionBaseline().SameConfiguration(selection)))return;
    if(!ui_enabled) {
        // OFF owns no active lanes. Save the complete desired selection, not
        // the empty runtime selection; Master ON consumes this saved snapshot.
        ngx_environment::SaveSelection(normal_session_path,selection,saved_selection);
        Write("session_saved",",\"after_apply\":true,\"enabled\":false,\"load_deferred\":true,\"lane_count\":"+std::to_string(selection.lanes.size()));
        return;
    }
    ngx_environment::usage::Check(selection);
    RequestSession(std::move(selection),reload_mask);save_pending_selection=true;
}
void ApplyPanelSelection() {
    const auto& panel=environment_panel;
    if(SkipUnchangedApply(panel.SameChoices(UserSelectionBaseline()),false))return;
    ApplyUserSelection(panel.Selection(ngx_managed::selection));
}
bool RetireSession(reshade::api::effect_runtime* runtime,bool asynchronous=false) {
    if(asynchronous && (!ngx_source::startup.Poll() || !ngx_source::startup.PollLanes()))return false;
    completed_overlay.clear(runtime);
    ngx_source::ui_presenter.ClearOverlay();
    twinmeleon::downstream_replay::session_boundary_changed();
    if(!asynchronous){twmn_gpu_shutdown::Checkpoint("source_runtime","before_startup_join",nullptr);ngx_source::startup.Join();}
    twmn_gpu_shutdown::Window diagnostic_window;
    auto* diagnostic_device=runtime->get_device();
    auto* device12=diagnostic_device->get_api()==reshade::api::device_api::d3d12?reinterpret_cast<ID3D12Device*>(diagnostic_device->get_native()):nullptr;
    auto* device11=diagnostic_device->get_api()==reshade::api::device_api::d3d11?reinterpret_cast<ID3D11Device*>(diagnostic_device->get_native()):nullptr;
    twmn_gpu_shutdown::Checkpoint("source_runtime","before_runtime_queue_idle",device12,{},{},device11);
    scene_resume_pending=nullptr;
    auto queue=runtime->get_command_queue(); queue->flush_immediate_command_list(); queue->wait_idle();
    twmn_gpu_shutdown::Checkpoint("source_runtime","after_runtime_queue_idle",device12,{},{},device11);
    {
        std::scoped_lock input_lock(ngx_source::game_input.mutex);
        if(ngx_source::game_input.window) ngx_source::game_input.Detach();
        ngx_source::ui_presenter.Reset(runtime->get_device());
    }
    if(ngx_source::asynchronous_startup) {
        ngx_source::startup.Retire();if(!asynchronous)ngx_source::startup.Join();
    } else {ngx_source::StopManaged();ngx_source::session.reset();}
    ngx_source::returned_evaluation=0; ngx_source::pair_frame=0;ngx_presentation_frame::frames.reset();
    ngx_source11::bridge.reset();
    { std::scoped_lock panel_lock(ngx_source::local_panel_mutex); ngx_source::local_panel_buttons=0; ngx_source::local_panel_keyboard=false; }
    continuation::Retire();
    twmn_gpu_shutdown::Checkpoint("source_runtime","after_session_retirement",device12,{},{},device11);
    return true;
}
std::unique_ptr<twmn_gpu_shutdown::Window> process_shutdown_diagnostics;
void SourceClosing() {
    twmn_gpu_shutdown::Checkpoint("source_window","window_close_received",nullptr);
    std::scoped_lock lifecycle_lock(ngx_source::lifecycle_mutex);
    if(!process_shutdown_diagnostics)process_shutdown_diagnostics=std::make_unique<twmn_gpu_shutdown::Window>();
    twmn_gpu_shutdown::Checkpoint("source_window","before_helpers_retirement",nullptr);
    // No graphics work is submitted on the window thread. Every published frame
    // already has consumed GPU completion; stop helpers before game teardown.
    ngx_workspace::change.picker.cancel();
    if(ngx_workspace::change.work.valid())ngx_workspace::change.work.wait();
    if(plugin_catalog.worker.valid()) {
        try{plugin_catalog.worker.get();}
        catch(const std::runtime_error& error){Write("plugin_environment_failed",",\"operation\":\"finish before source close\",\"detail\":"+JsonString(error.what()));}
    }
    close_requested=true; ngx_source::enabled=ngx_source::replace_evaluation=false;
    pending_session.reset(); ngx_source::startup.Join();
    if(ngx_source::asynchronous_startup){ngx_source::startup.Retire(false);ngx_source::startup.Join();}
    else {ngx_source::Finish();ngx_source::StopManaged();}
    if(auto* source=ngx_source::session?ngx_source::session.get():ngx_source::startup.constructed.get())source->ShutdownCheckpoint("after_window_close_helpers_retirement");
    Write("source_close",",\"evaluations\":"+std::to_string(evaluations.load())+",\"method\":\"WM_CLOSE\"");
}
unsigned long long ActiveFrameCounter() {return ngx_source::lane_count && (ngx_source::late_input || ngx_source::staged_transport)?reshade_source::frames:evaluations.load();}
void ApplyPendingSession(reshade::api::effect_runtime*) {
    if(!pending_session || !ngx_source::frames.empty() || ngx_source::startup.Rebuilding()) return;
    const bool synchronous=!pending_session->AsynchronousStartup(ngx_pixels::Config().synchronous_startup);
    const bool synchronous_retirement=ngx_managed::selection.SynchronousRetirement(*pending_session,ngx_pixels::Config().synchronous_startup);
    // The outgoing session owns its shutdown policy. Switching the next startup
    // to async cannot release a synchronously managed session in the background.
    if(synchronous_retirement)ngx_source::startup.Join();
    else if(!ngx_source::startup.Poll())return;
    if(ngx_source::session && selection_changes && !selection_retiring) {
        for(unsigned slot=0;slot<2;++slot)if((selection_changes&(1u<<slot)) && ngx_source::startup.LaneBusy(slot))return;
        for(unsigned slot=0;slot<2;++slot)if(selection_changes&(1u<<slot)) {
            ngx_source::ui_presenter.DetachLane(slot);
            ngx_source::startup.RetireLane(slot);
        }
        selection_retiring=true;
        if(!synchronous_retirement)return;
    }
    if(synchronous_retirement)ngx_source::startup.Join();
    ngx_source::startup.PollLanes();
    for(unsigned slot=0;slot<2;++slot)if((selection_changes&(1u<<slot)) && ngx_source::startup.LaneBusy(slot))return;
    const auto changes=selection_changes;
    output_status.clear(changes);
    selection_retiring=false;
    const auto previous_lane_count=ngx_managed::selection.lanes.size();
    ngx_managed::selection=std::move(*pending_session);pending_session.reset();selection_changes=0;
    // An intentional unload cannot inherit a retired host's error or image.
    for(unsigned slot=0;slot<2;++slot)if(ngx_managed::selection.Index(slot)<0) {
        lane_errors[slot].clear();failed_lane_retirement&=~(1u<<slot);output_status.clear(1u<<slot);
    }
    ngx_managed::ConfigureInputs();
    // Switch only after the old lane workers have retired. Reuse the existing
    // synchronous input/return path; never carry an async bootstrap discard mask.
    ngx_source::asynchronous_startup=!synchronous;
    if(synchronous && changes && ngx_source::session) {
        ngx_source::session->bootstrap_consumers=0;
        ngx_source::session->has_completed=false;
        ngx_source::returned_evaluation=0;ngx_source::pair_frame=0;ngx_presentation_frame::frames.reset();
    }
    unsigned comparison_pair;
    {std::scoped_lock display_lock(ngx_source::display_mutex);comparison_pair=ngx_source::display.pair=ngx_source::ComparisonAfterSelection(ngx_source::display.pair,previous_lane_count,ngx_managed::selection.lanes.size(),ngx_managed::selection.lanes.empty()?0:ngx_managed::selection.lanes[0].slot);}
    if(ngx_source::session)for(unsigned slot=0;slot<2;++slot)if(changes&(1u<<slot)) {
        ngx_source::ui_presenter.ResetLane(slot);lane_errors[slot].clear();failed_lane_retirement&=~(1u<<slot);
        if(ngx_source::input_contracts[slot].stages)ngx_source::startup.StartLane(slot,ngx_managed::Starter(slot));
    }
    // Start both selected lanes with the same existing loader, then join only
    // in the requested blocking mode. Async mode retains its per-lane polling.
    if(synchronous)ngx_source::startup.Join();
    Write("session_startup_policy",",\"synchronous\":"+std::string(synchronous?"true":"false")+",\"source\":\"apply_changes\",\"changed_lanes\":"+std::to_string(changes));
    if(!session_exercise.selections.empty())session_exercise.stage_begin.reset();
    ngx_source::replace_evaluation=ngx_source::native_ui=!ngx_managed::selection.lanes.empty();
    if(!ngx_source::input_contracts[ngx_source::ui_top].stages)ngx_source::ui_top=ngx_managed::selection.Index(1)>=0?1:0;
    std::string ids="[";
    for(const auto& entry:ngx_managed::selection.lanes) { if(ids.size()>1) ids+=','; ids+=JsonString(entry.id); }
    Write("session_applied",",\"generation\":"+std::to_string(ngx_host::transport_generation)+",\"lane_count\":"+std::to_string(ngx_source::lane_count)+",\"ids\":"+ids+"],\"laneA\":"+JsonString(ngx_managed::selection.Id(0))+",\"laneB\":"+JsonString(ngx_managed::selection.Id(1))+",\"comparison_pair\":"+std::to_string(comparison_pair)+",\"last_evaluation\":"+std::to_string(evaluations.load())+",\"changed_lanes\":"+std::to_string(changes)+",\"unchanged_hosts_preserved\":true,\"input_detached\":false");
    if(!ngx_source::session)ngx_source::startup.Reset();
    environment_panel.status.clear();
    if(save_pending_selection) {
        ngx_environment::SaveSelection(normal_session_path,ngx_managed::selection,saved_selection);
        save_pending_selection=false;
        Write("session_saved",",\"after_apply\":true");
    }
}
#include "workspace_migration.inl"
#include "plugin_environment_management.inl"
void ExerciseSession(unsigned game_frame) {
    auto& test=session_exercise;
    if(test.selections.empty() || test.done || pending_session) return;
    if(!test.start_gate.empty()) {
        if(!std::filesystem::exists(test.start_gate))return;
        test.start_gate.clear();
        Write("session_exercise_released",",\"game_frame\":"+std::to_string(game_frame));
    }
    const auto evaluation=static_cast<unsigned long long>(game_frame);
    const bool completed=ngx_source::lane_count?ngx_source::session && !ngx_source::startup.Preparing() && ngx_source::returned_evaluation.load()!=0 && ngx_source::session->has_completed && std::all_of(ngx_managed::selection.lanes.begin(),ngx_managed::selection.lanes.end(),[](const auto& lane){return ngx_source::ui_presenter.Ready(lane.slot);}):true;
    if(!completed) {test.stage_begin.reset();return;}
    // This opt-in fixture counts only after real processing and UI transport
    // are active. Native frames during asynchronous preparation prove no host
    // processing and must not immediately advance the next selection.
    if(!test.stage_begin)test.stage_begin=evaluation;
    if(ngx_source::lane_count && !test.menus_sent && evaluation-*test.stage_begin>=4) {
        std::scoped_lock input_lock(ngx_source::game_input.mutex);
        for(const auto& entry:ngx_managed::selection.lanes) {
            const auto i=entry.slot;
            if(ngx_source::session->shared->ui.outputs[i].ui_open)continue;
            const auto key=test.menu_keys.at(entry.id);
            ngx_source::game_input.Post(i,WM_KEYDOWN,key,1); ngx_source::game_input.Post(i,WM_KEYUP,key,static_cast<LPARAM>(0xc0000001));
            Write("diagnostic_menu_key",",\"lane\":"+std::to_string(i)+",\"generation\":"+std::to_string(ngx_host::transport_generation)+",\"key\":"+std::to_string(key));
        }
        test.menus_sent=true;
    }
    if(evaluation-*test.stage_begin<24) return;
    Write("session_exercise_stage",",\"generation\":"+std::to_string(ngx_host::transport_generation)+",\"lane_count\":"+std::to_string(ngx_source::lane_count)+",\"first_evaluation\":"+std::to_string(*test.stage_begin+1)+",\"last_evaluation\":"+std::to_string(evaluation)+",\"a_open\":"+std::to_string(ngx_source::session?ngx_source::session->shared->ui.outputs[0].ui_open:0)+",\"b_open\":"+std::to_string(ngx_source::session?ngx_source::session->shared->ui.outputs[1].ui_open:0));
    if(test.next==test.selections.size()) {
        ngx_source::exercise_input=false;
        if(!ngx_source::open_menus)ngx_source::game_input.FinishExercise();
        test.done=true;
        Write("session_exercise_complete",",\"physical_input_restored\":"+std::string(ngx_source::open_menus?"false":"true"));
        return;
    }
    if(test.save_selection) {
        // Exercise the button's lazy resolution path, not prebuilt sessions
        // that hide package inspection from no-change Apply tests.
        const auto& edited=test.selections[test.next++];
        environment_panel.a=edited.Id(0);environment_panel.b=edited.Id(1);
        environment_panel.startup_entry=edited.startup_entry;environment_panel.synchronous_startup=edited.synchronous_startup;
        ApplyPanelSelection();
    } else RequestSession(test.selections[test.next++]);
    test.stage_begin.reset(); test.menus_sent=false;
}
void ObservePanelInput(const twinmeleon::ui::panel_input_lifecycle& input,bool visible,bool binding) {
    if(!visible){std::scoped_lock panel_lock(ngx_source::local_panel_mutex);ngx_source::local_panel_visible=false;ngx_source::local_panel_buttons=0;ngx_source::local_panel_keyboard=false;return;}
    std::scoped_lock panel_lock(ngx_source::local_panel_mutex);
    ngx_source::local_panel_bounds={static_cast<LONG>(input.minimum.x),static_cast<LONG>(input.minimum.y),static_cast<LONG>(input.maximum.x),static_cast<LONG>(input.maximum.y)};
    ngx_source::local_panel_size=input.display_size; ngx_source::local_panel_visible=visible; ngx_source::local_panel_keyboard=input.keyboard||binding;
    // A modal can extend outside the parent panel. Its whole source window is
    // blocked, not just the old parent rectangle, including host input routing.
    if(input.modal){ngx_source::local_panel_bounds={0,0,static_cast<LONG>(input.display_size.x),static_cast<LONG>(input.display_size.y)};ngx_source::local_panel_keyboard=true;}
    ngx_source::local_panel_buttons&=input.buttons;
}
HRESULT STDMETHODCALLTYPE ObserveSignatureCreate(ID3D12Device *device,const D3D12_COMMAND_SIGNATURE_DESC *description,
    ID3D12RootSignature *root,REFIID iid,void **output) {
    const auto result=original_signature_create(device,description,root,iid,output);
    if(SUCCEEDED(result) && description && output && *output) {
        Microsoft::WRL::ComPtr<ID3D12CommandSignature> signature;
        if(SUCCEEDED(static_cast<IUnknown *>(*output)->QueryInterface(IID_PPV_ARGS(&signature))))
            twinmeleon::downstream_replay::command_signature(signature.Get(),*description,root!=nullptr);
    }
    return result;
}
void InitDevice(reshade::api::device* device) {
    ngx_existing_render_targets::Add(device);
    continuation::presentation_view_resource=&ngx_existing_render_targets::PresentationResource;
    bool post_effects=false;
    reshade::get_config_value(nullptr,"Twinmeleon","AudienceGamePostEffects",post_effects);
    bool audience=true;
    reshade::get_config_value(nullptr,"Twinmeleon","AudienceOutputEnabled",audience);
    twinmeleon::game_post_effects_session::apply(post_effects,audience);
    try { ConfigureNormalStartup(); }
    catch(const std::runtime_error& error) { ReportSourceFailure("normal session configuration",error); }
    Write("device", ",\"api\":" + std::to_string(static_cast<unsigned>(device->get_api())) + ",\"native\":" + std::to_string(device->get_native()));
    if(device->get_api()==reshade::api::device_api::d3d12 && ngx_source_validation::Enabled()) {
        const auto validation=ngx_source_validation::Install(reinterpret_cast<ID3D12Device*>(device->get_native()),
            [](D3D12_MESSAGE_SEVERITY severity,D3D12_MESSAGE_ID id,const char* description) {
                const auto level=severity<=D3D12_MESSAGE_SEVERITY_ERROR?twinmeleon::logging::Level::error:twinmeleon::logging::Level::warn;
                twinmeleon::logging::Checkpoint(level,"{\"event\":\"d3d12_validation\",\"severity\":"+std::to_string(severity)
                    +",\"id\":"+std::to_string(id)+",\"detail\":"+JsonString(description?description:"")
                    +(severity<=D3D12_MESSAGE_SEVERITY_ERROR && twinmeleon::downstream_replay::command_replay_depth?ngx_command_tape::Diagnostics():"")
                    +(severity<=D3D12_MESSAGE_SEVERITY_ERROR?ngx_resource_audit::Stack(32):"")+"}");
            });
        twinmeleon::logging::Checkpoint(twinmeleon::logging::Level::info,"{\"event\":\"d3d12_validation_attached\",\"hresult\":"
            +std::to_string(static_cast<unsigned>(validation))+"}");
    }
    if(device->get_api()==reshade::api::device_api::d3d12){ngx_source_context::Register(reinterpret_cast<ID3D12Device*>(device->get_native()));DiscoverSourceInit(12);}
    ngx_resource_audit::Device(device);
    // Normal mode must observe resources even when the saved plugin selection
    // is invalid. They can be created before the user repairs it and clicks Apply.
    if((processing_failed && !normal_startup) || (!continuation::enabled && !ngx_resource_audit::enabled) || device->get_api()!=reshade::api::device_api::d3d12) return;
    std::scoped_lock lock(hook_mutex);
    if(original_committed) return;
    if(!InitializeHooks("initialize resource hooks")) return;
    auto table=*reinterpret_cast<void***>(device->get_native()); void* trampoline=nullptr;
    if(!ngx_source_descriptor_copies::Install(table,HookStatus))return;
    if(!HookStatus(MH_CreateHook(table[17],reinterpret_cast<void*>(&ngx_source_descriptor_views::CreatedConstantBuffer),&trampoline),"native CBV observation hook"))return;
    ngx_source_descriptor_views::original_cbv=reinterpret_cast<ngx_source_descriptor_views::Cbv>(trampoline);
    if(!HookStatus(MH_QueueEnableHook(table[17]),"native CBV observation enable"))return;
    if(!HookStatus(MH_CreateHook(table[18],reinterpret_cast<void*>(&ngx_source_descriptor_views::CreatedNative),&trampoline),"native SRV observation hook"))return;
    ngx_source_descriptor_views::original_srv=reinterpret_cast<ngx_source_descriptor_views::Srv>(trampoline);
    if(!HookStatus(MH_QueueEnableHook(table[18]),"native SRV observation enable"))return;
    // Targets created during engine startup can first be bound in a later
    // level. Observe them before the lazy command/discovery hooks exist.
    if(!HookStatus(MH_CreateHook(table[20],reinterpret_cast<void*>(&ngx_source_descriptor_views::CreatedRenderTarget),&trampoline),"native RTV observation hook"))return;
    ngx_source_descriptor_views::original_rtv=reinterpret_cast<ngx_source_descriptor_views::Rtv>(trampoline);
    if(!HookStatus(MH_QueueEnableHook(table[20]),"native RTV observation enable"))return;
    if(!HookStatus(MH_CreateHook(table[21],reinterpret_cast<void*>(&ngx_source_descriptor_views::CreatedDepthStencil),&trampoline),"native DSV observation hook"))return;
    ngx_source_descriptor_views::original_dsv=reinterpret_cast<ngx_source_descriptor_views::Dsv>(trampoline);
    if(!HookStatus(MH_QueueEnableHook(table[21]),"native DSV observation enable"))return;
    if(!HookStatus(MH_CreateHook(table[27],reinterpret_cast<void*>(&ObserveCommitted),&trampoline),"committed resource hook")) return;
    original_committed=reinterpret_cast<Committed>(trampoline);
    if(!HookStatus(MH_QueueEnableHook(table[27]),"committed resource enable")) return;
    if(!HookStatus(MH_CreateHook(table[29],reinterpret_cast<void*>(&ObservePlaced),&trampoline),"placed resource hook")) return;
    original_placed=reinterpret_cast<Placed>(trampoline);
    if(!HookStatus(MH_QueueEnableHook(table[29]),"placed resource enable")) return;
    if(!HookStatus(MH_CreateHook(table[41],reinterpret_cast<void*>(&ObserveSignatureCreate),&trampoline),"command signature hook"))return;
    original_signature_create=reinterpret_cast<SignatureCreate>(trampoline);
    if(!HookStatus(MH_QueueEnableHook(table[41]),"command signature enable"))return;
    {
        if(!HookStatus(MH_CreateHook(table[19],reinterpret_cast<void*>(&ObserveAuditUav),&trampoline),"native UAV observation hook"))return;
        original_audit_uav=reinterpret_cast<Uav>(trampoline);
        if(!HookStatus(MH_QueueEnableHook(table[19]),"audit UAV counter enable"))return;
    }
    if(HookStatus(MH_ApplyQueued(),"enable resource hooks")) Write("resource_hooks_enabled");
}
void InitObservationResource(reshade::api::device* device,const reshade::api::resource_desc&,const reshade::api::subresource_data*,reshade::api::resource_usage initial,reshade::api::resource resource) {
    if(device->get_api()!=reshade::api::device_api::d3d12)return;
    auto* original=reinterpret_cast<ID3D12Resource*>(resource.handle);
    if(continuation::enabled)if(const auto state=ngx_initial_resource_state::Created(original,initial)) {
        twinmeleon::downstream_replay::created(original,*state);
        ngx_raytracing_observation::Created(original,*state);
    }
    if(ngx_observation_copy::enabled)ngx_observation_copy::Created(original);
}
void DestroyObservationDevice(reshade::api::device* device) {
    Write("source_device_destroyed",",\"api\":"+std::to_string(static_cast<unsigned>(device->get_api()))+
        ",\"device\":"+std::to_string(device->get_native())+",\"close_requested\":"+(close_requested?"true":"false"));
    ngx_existing_render_targets::Remove(device);
    if(device->get_api()==reshade::api::device_api::d3d12)
        ngx_source_validation::Remove(reinterpret_cast<ID3D12Device*>(device->get_native()));
    if(close_requested)twmn_gpu_shutdown::Checkpoint("source_device","destroy_device_callback",
        device->get_api()==reshade::api::device_api::d3d12?reinterpret_cast<ID3D12Device*>(device->get_native()):nullptr,{},{},
        device->get_api()==reshade::api::device_api::d3d11?reinterpret_cast<ID3D11Device*>(device->get_native()):nullptr);
    if(device->get_api()==reshade::api::device_api::d3d12)
        twinmeleon::downstream_replay::retire_device(reinterpret_cast<ID3D12Device*>(device->get_native()));
}
void DestroyResource(reshade::api::device* device,reshade::api::resource resource) {
    if(device->get_api()==reshade::api::device_api::d3d12) {
        auto* original=reinterpret_cast<ID3D12Resource*>(resource.handle);
        ngx_existing_depth_views::Forget(reinterpret_cast<ID3D12Device*>(device->get_native()),original);
        twinmeleon::downstream_replay::forget(original);continuation::ForgetResource(original);ngx_raytracing_observation::Forgotten(original);
    }
}
bool IsD3D12(reshade::api::command_list* list) { return list->get_device()->get_api() == reshade::api::device_api::d3d12; }
void InitList(reshade::api::command_list* list) {
    if (!IsD3D12(list)) return;
    const auto native = list->get_native();
    auto object = reinterpret_cast<ID3D12CommandList*>(native);
    const auto result = object->SetPrivateData(list_key, sizeof(native), &native);
    if (FAILED(result)) Write("observer_error", ",\"operation\":\"list marker\",\"hresult\":" + std::to_string(result));
    continuation::Attach(reinterpret_cast<ID3D12GraphicsCommandList*>(native));
}
void ResetList(reshade::api::command_list* list) {
    if (!twmn_diagnostics::Detailed() || !IsD3D12(list)) return;
    std::scoped_lock lock(state_mutex); auto& state = lists[list->get_native()]; ++state.reset; state.evaluates = 0;
}
void ListEvent(const char* event, reshade::api::command_list* list, reshade::api::command_queue* queue = nullptr) {
    if (!twmn_diagnostics::Detailed() || !IsD3D12(list)) return;
    ListState state;
    { std::scoped_lock lock(state_mutex); state = lists[list->get_native()]; }
    // Output consumers can be ordinary lists without another NGX evaluation.
    if (state.evaluates || std::strcmp(event, "submit") == 0) Write(event, ",\"list\":" + std::to_string(list->get_native()) + ",\"reset\":" + std::to_string(state.reset)
        + ",\"evaluates\":" + std::to_string(state.evaluates) + ",\"queue\":" + std::to_string(queue ? queue->get_native() : 0));
}
void CloseList(reshade::api::command_list* list) { ListEvent("close", list); }
void ExecuteList(reshade::api::command_queue* queue, reshade::api::command_list* list) {
    // Resource copies can precede the first NGX module/Present. ReShade already
    // reports those real submissions; do not leave their snapshots unsubmitted
    // until a later write happens. Once installed, ExecuteSplit owns the commit
    // at each actual prefix/continuation submission instead.
    if(ngx_observation_copy::enabled && !continuation::original_execute && IsD3D12(list))
        continuation::CommitList(reinterpret_cast<ID3D12CommandQueue*>(queue->get_native()),
            reinterpret_cast<ID3D12CommandList*>(list->get_native()));
    ListEvent("submit", list, queue);
}
void DestroyList(reshade::api::command_list* list) {
    if (!IsD3D12(list)) return;
    twinmeleon::downstream_replay::reset(reinterpret_cast<ID3D12GraphicsCommandList*>(list->get_native()));
    continuation::Detach(reinterpret_cast<ID3D12GraphicsCommandList*>(list->get_native()));
    std::scoped_lock lock(state_mutex); lists.erase(list->get_native());
}
void Barrier(reshade::api::command_list* list, uint32_t count, const reshade::api::resource* resources, const reshade::api::resource_usage* before, const reshade::api::resource_usage* after) {
    if (!twmn_diagnostics::Detailed() || !IsD3D12(list) || !CaptureActive(evaluations.load())) return;
    for (uint32_t i = 0; i < count; ++i) {
        auto object = reinterpret_cast<ID3D12Resource*>(resources[i].handle);
        const auto id = Marker(object, resource_key);
        if (id) Write("barrier", ",\"list\":" + std::to_string(list->get_native()) + ",\"resource\":" + std::to_string(id)
            + ",\"native_resource\":" + std::to_string(resources[i].handle)
            + ",\"before_usage\":" + std::to_string(static_cast<unsigned>(before[i])) + ",\"after_usage\":" + std::to_string(static_cast<unsigned>(after[i])));
    }
}
D3D12_RESOURCE_DESC PresentationDescription(ID3D12CommandQueue* queue) {
    std::scoped_lock lock(swapchain_mutex);
    return source_presentations.Description(source_window,reinterpret_cast<uint64_t>(queue));
}
std::string RuntimeLifecycleFields(reshade::api::effect_runtime* runtime) {
    ngx_host::GraphicsIdentityLastError preserve_error;
    const auto api=runtime->get_device()->get_api();
    if(api!=reshade::api::device_api::d3d11 && api!=reshade::api::device_api::d3d12)return ",\"dxgi\":false";
    DXGI_SWAP_CHAIN_DESC desc{};
    const auto native=runtime->get_native();
    const auto result=reinterpret_cast<IDXGISwapChain*>(native)->GetDesc(&desc);
    return ",\"runtime\":"+std::to_string(reinterpret_cast<uintptr_t>(runtime))+
        ",\"swapchain\":"+std::to_string(native)+
        ",\"device\":"+std::to_string(runtime->get_device()->get_native())+
        ",\"queue\":"+std::to_string(runtime->get_command_queue()->get_native())+
        ",\"description_hresult\":"+std::to_string(static_cast<unsigned>(result))+
        ",\"width\":"+std::to_string(desc.BufferDesc.Width)+
        ",\"height\":"+std::to_string(desc.BufferDesc.Height)+
        ",\"format\":"+std::to_string(static_cast<unsigned>(desc.BufferDesc.Format))+
        ",\"buffers\":"+std::to_string(desc.BufferCount)+
        ",\"flags\":"+std::to_string(desc.Flags);
}
void InitSwapchain(reshade::api::swapchain* swapchain, bool resize) {
    const auto api=swapchain->get_device()->get_api();
    if(api!=reshade::api::device_api::d3d12 && api!=reshade::api::device_api::d3d11) return;
    ngx_source::source_api=api==reshade::api::device_api::d3d11?11u:12u;
    ngx_source::PresentationMetadata::Swapchain presentation;
    presentation.native=swapchain->get_native();
    DXGI_SWAP_CHAIN_DESC desc{};
    ngx_host::Check(reinterpret_cast<IDXGISwapChain*>(presentation.native)->GetDesc(&desc),"Source presentation description");
    presentation.description.Width=desc.BufferDesc.Width;presentation.description.Height=desc.BufferDesc.Height;presentation.description.Format=desc.BufferDesc.Format;
    std::vector<ID3D12Resource*> buffers;
    if(api==reshade::api::device_api::d3d12)
        for(unsigned i=0;i<swapchain->get_back_buffer_count();++i)buffers.push_back(reinterpret_cast<ID3D12Resource*>(swapchain->get_back_buffer(i).handle));
    for(auto* buffer:buffers)ngx_presentation_frame::frames.track(reinterpret_cast<uint64_t>(buffer));
    {
        std::scoped_lock lock(swapchain_mutex);
        source_presentations.swapchains[swapchain]=presentation;
        if(api==reshade::api::device_api::d3d12)swapchain_buffers[swapchain]=std::move(buffers);
    }
    Write("swapchain_initialized",",\"source_api\":\""+std::string(api==reshade::api::device_api::d3d11?"D3D11":"D3D12")+"\""+
        ",\"resize\":"+std::string(resize?"true":"false")+
        ",\"swapchain\":"+std::to_string(presentation.native)+
        ",\"hwnd\":"+std::to_string(reinterpret_cast<uintptr_t>(swapchain->get_hwnd()))+
        ",\"width\":"+std::to_string(desc.BufferDesc.Width)+",\"height\":"+std::to_string(desc.BufferDesc.Height)+
        ",\"format\":"+std::to_string(static_cast<unsigned>(desc.BufferDesc.Format))+
        ",\"buffers\":"+std::to_string(desc.BufferCount));
}
void DestroySwapchain(reshade::api::swapchain* swapchain, bool resize) {
    std::vector<ID3D12Resource*> buffers;
    {std::scoped_lock lock(swapchain_mutex); source_presentations.swapchains.erase(swapchain);auto found=swapchain_buffers.find(swapchain);if(found!=swapchain_buffers.end()){buffers=std::move(found->second);swapchain_buffers.erase(found);}}
    // ReShade reset has drained the presentation queue. RetireSession also
    // drained delegated work; the common owner also retires cached tape leases.
    if(const auto error=continuation::RetireBackBuffers(buffers);!error.empty())
        Write("observer_error",",\"operation\":\"swapchain replay retirement\",\"detail\":"+JsonString(error));
    for(auto* buffer:buffers)ngx_presentation_frame::frames.forget(reinterpret_cast<uint64_t>(buffer));
    Write("swapchain_recording_retired",",\"resize\":"+std::string(resize?"true":"false")+
        ",\"swapchain\":"+std::to_string(swapchain->get_native()));
}
reshade::api::color_space ScreenshotColorSpace(reshade::api::effect_runtime* runtime) {
    const auto native=runtime->get_native();
    reshade::api::swapchain* matching=nullptr;
    {
        std::scoped_lock lock(swapchain_mutex);
        for(const auto& [swapchain,presentation]:source_presentations.swapchains)
            if(presentation.native==native){matching=swapchain;break;}
    }
    // The runtime callback keeps its swapchain alive; query DXGI outside our lock.
    if(matching)return matching->get_color_space();
    throw std::runtime_error("No matching public swapchain for screenshot color space");
}
bool NativeScene(reshade::api::effect_runtime*,reshade::api::resource_view,unsigned,reshade::api::resource_usage,const char*,bool=false);
void InitRuntime(reshade::api::effect_runtime* runtime) {
    Write("runtime_initialized",RuntimeLifecycleFields(runtime));
    if(normal_startup)twinmeleon::downstream_replay::defer_present_finish.store(
        reshade_source::IndependentSceneEnabled(),std::memory_order_release);
    if(normal_startup)reshade_source::ObserveIndependentCommands(runtime);
    if(normal_startup && normal_configuration_attempted && !twinmeleon::logging::Configured())
        twinmeleon::logging::Configure(twinmeleon::logging::DefaultDirectory(addon_module),"game",0,[](const char* message){reshade::log::message(reshade::log::level::error,message);});
    const ngx_source::PresentationMetadata::Runtime identity{runtime->get_native(),runtime->get_command_queue()->get_native(),runtime->get_hwnd(),runtime->get_device()->get_api()};
    std::scoped_lock lock(swapchain_mutex);source_presentations.runtimes[runtime]=identity;
}
void Present(reshade::api::command_queue* queue, reshade::api::swapchain* swapchain, const reshade::api::rect*, const reshade::api::rect*, uint32_t, const reshade::api::rect*) {
    if (queue->get_device()->get_api() != reshade::api::device_api::d3d12 && queue->get_device()->get_api()!=reshade::api::device_api::d3d11) return;
    const auto window=static_cast<HWND>(swapchain->get_hwnd());
    if(twmn_diagnostics::Detailed() && queue->get_device()->get_api()==reshade::api::device_api::d3d12) {
        const auto buffer=swapchain->get_current_back_buffer();
        const auto marker=ResourceMarker(reinterpret_cast<ID3D12Resource*>(buffer.handle));
        Write("present_input",",\"swapchain\":"+std::to_string(swapchain->get_native())+",\"back_buffer\":"+std::to_string(buffer.handle)+",\"resource\":"+std::to_string(marker)+",\"queue\":"+std::to_string(queue->get_native())+",\"latest_evaluation\":"+std::to_string(evaluations.load()));
    }
    if(queue->get_device()->get_api()==reshade::api::device_api::d3d12)twinmeleon::downstream_replay::diagnostic_present_boundary(false);
    if(ngx_cost::Enabled()) {
        UINT count=0;
        if(SUCCEEDED(reinterpret_cast<IDXGISwapChain*>(swapchain->get_native())->GetLastPresentCount(&count))) {
            static std::map<void*,UINT> counts;
            std::scoped_lock lock(swapchain_mutex);
            const auto [entry,first]=counts.try_emplace(window,count);
            if(!first){ngx_cost::counters[ngx_cost::source_game_present].calls.fetch_add(static_cast<UINT>(count-entry->second),std::memory_order_relaxed);entry->second=count;}
        }
    }
    HookLoadedNgx(queue);
    if(continuation::enabled && queue->get_device()->get_api()==reshade::api::device_api::d3d12 &&
       !twmn_source_presentation::OwnsScene(window))continuation::Retire();
    reshade::api::effect_runtime* runtime=nullptr,*presentation_runtime=nullptr;
    {
        std::scoped_lock lock(swapchain_mutex);
        ++present_frame;
        const bool generated_stream=twmn_source_presentation::OwnsScene(window);
        if(!generated_stream && (!source_window || source_window==window))UpdateGameNgxActivity();
        const auto frame=source_frames.PhysicalFrame(generated_stream);
        present_states[swapchain]={evaluations.load(),ngx_source::returned_evaluation.load(),source_calls.load(),frame};
        if(normal_startup && ngx_source::staged_transport)runtime=source_presentations.RuntimeFor(swapchain);
        if(ngx_presentation_frame::frames.enabled())presentation_runtime=runtime?runtime:source_presentations.RuntimeFor(swapchain);
    }
    if(runtime && NativeScene(runtime,{},ngx_host::present_stage,reshade::api::resource_usage::present,"present"))scene_resume_pending=runtime;
    if(presentation_runtime && !twmn_source_presentation::OwnsScene(window)) {
        const auto identity=reinterpret_cast<uint64_t>(presentation_runtime);
        ngx_presentation_frame::frames.seal(swapchain->get_current_back_buffer().handle,identity);
        if(twmn_diagnostics::Detailed())if(const auto frame=ngx_presentation_frame::frames.presented_runtime(identity))
            Write("presentation_frame_selected",",\"runtime\":"+std::to_string(identity)+",\"source_sequence\":"+std::to_string(frame->source)+",\"transport_sequence\":"+std::to_string(frame->sequence)+",\"latest_evaluation\":"+std::to_string(evaluations.load())+",\"animation_divider\":"+std::to_string(frame->display.animation.divider));
    }
    if(const auto summary=ngx_cost::Summary("source");!summary.empty()) {
        std::scoped_lock lifecycle_lock(ngx_source::lifecycle_mutex);
        twinmeleon::downstream_replay::final_frame downstream;
        WriteRecord("runtime_cost",summary+",\"g3_requested\":"+std::to_string(twinmeleon::downstream_replay::publishing())+
            ",\"audience_requested\":"+std::to_string(ngx_source::audience_enabled)+
            ",\"host_completed\":"+std::to_string(ngx_source::session && ngx_source::session->has_completed)+
            ",\"g3_frame\":"+std::to_string(twinmeleon::downstream_replay::latest(downstream)?downstream.source:0),true);
    }
}
void FinishPresent(reshade::api::command_queue* queue,reshade::api::swapchain* swapchain) {
    if(const auto stopped=twmn_diagnostics::StopFields(); !stopped.empty()) WriteRecord("trace_stopped",stopped,true);
    if(queue->get_device()->get_api()!=reshade::api::device_api::d3d12 && queue->get_device()->get_api()!=reshade::api::device_api::d3d11) return;
    PresentState state;
    { std::scoped_lock lock(swapchain_mutex); const auto found=present_states.find(swapchain); if(found==present_states.end()) return; state=found->second; present_states.erase(found); }
    LARGE_INTEGER now{}; QueryPerformanceCounter(&now);
    if(!ngx_source::startup.activated.load(std::memory_order_acquire)) {
        std::scoped_lock lifecycle_lock(ngx_source::lifecycle_mutex);ngx_source::startup.Presented();
    }
    if(normal_startup || state.returned) source_window=static_cast<HWND>(swapchain->get_hwnd());
    if(twmn_diagnostics::Detailed()) Write("finish_present",",\"qpc\":"+std::to_string(now.QuadPart)+",\"swapchain\":"+std::to_string(swapchain->get_native())+",\"hwnd\":"+std::to_string(reinterpret_cast<uintptr_t>(swapchain->get_hwnd()))+",\"game_frame\":"+std::to_string(state.frame)+",\"evaluation\":"+std::to_string(state.evaluation)+",\"returned_evaluation\":"+std::to_string(state.returned)+",\"source_calls\":"+std::to_string(state.source_calls));
    if (!normal_startup && !close_requested && (processing_failed || (!manual && evaluations.load() >= capture_evaluations && (!snapshot_requested || snapshot_done)))) {
        close_requested = true;
        const auto window = static_cast<HWND>(swapchain->get_hwnd());
        Write(processing_failed ? "capture_failed" : "capture_complete", ",\"evaluations\":" + std::to_string(evaluations.load())
            + ",\"window_visible\":" + std::to_string(IsWindowVisible(window) != FALSE));
        if(ngx_source::game_input.window)ngx_source::game_input.Detach();
        ngx_source::Finish();
        PostMessageW(window, WM_CLOSE, 0, 0);
    }
}
bool NativeScene(reshade::api::effect_runtime* runtime,reshade::api::resource_view rtv,unsigned stage,
                 reshade::api::resource_usage state,const char* boundary,bool source_effects) {
    if(twmn_source_presentation::OwnsScene(static_cast<HWND>(runtime->get_hwnd())))return false;
    std::scoped_lock lifecycle_lock(ngx_source::lifecycle_mutex);
    if(!normal_startup || !ui_enabled || close_requested || processing_failed || !normal_error.empty() || (!ngx_source::late_input && !ngx_source::staged_transport) || !ngx_source::lane_count)return false;
    if(twinmeleon::downstream_replay::publishing() && twinmeleon::downstream_replay::failure_context::stopped.load(std::memory_order_acquire))return false;
    const auto api=runtime->get_device()->get_api();
    if(api!=reshade::api::device_api::d3d11 && api!=reshade::api::device_api::d3d12)return false;
    if(source_window && runtime->get_hwnd()!=source_window)return false;
    try {
        if(ngx_source::asynchronous_startup)ngx_source::startup.Poll();
        const auto input=reshade_source::Observe(runtime,rtv);
        if(input.color!=runtime->get_current_back_buffer())return false; // Exclude explicit off-screen render_effects calls.
        const auto game_frame=source_frames.Current();
        source_window=static_cast<HWND>(runtime->get_hwnd());
        // Both startup policies use AcceptInput's bank rebinding. A texture
        // shape change does not retire the plugin or its accumulated history.
        reshade_source::ProcessScene(runtime,input,stage,state,boundary,source_effects,game_frame);
        // Present's entry snapshot preceded these effects. Latch this returned
        // frame before UI can retire the session on the same presentation.
        const auto native=runtime->get_native();
        std::scoped_lock lock(swapchain_mutex);
        for(auto& [swapchain,present_state]:present_states)if(source_presentations.Matches(swapchain,native))
            present_state.returned=ngx_source::returned_evaluation.load();
        return true;
    } catch(const twinmeleon::downstream_replay::frame_unavailable& error) {
        ReportAudienceFrameUnavailable("optional audience frame",error.what());
    } catch(const ngx_host::HostFailure& error) {HostFailed("ReShade source/host boundary",error);}
    catch(const std::runtime_error& error) {
        Write("observer_error",",\"operation\":\"ReShade source/host boundary\",\"detail\":"+JsonString(error.what()));
        if(api==reshade::api::device_api::d3d12 && ngx_source_validation::Enabled())
            continuation::ReportDred(reinterpret_cast<ID3D12Device*>(runtime->get_device()->get_native()));
        throw;
    }
    return false;
}
void LateScene(reshade::api::effect_runtime* runtime,reshade::api::command_list*,reshade::api::resource_view rtv,reshade::api::resource_view) {
    if(twmn_source_presentation::OwnsScene(static_cast<HWND>(runtime->get_hwnd())))return;
    std::scoped_lock lifecycle_lock(ngx_source::lifecycle_mutex);
    if(ngx_source::staged_transport) {
        if(scene_resume_pending!=runtime)return;
        // Offscreen render_effects calls do not finish this back buffer's scene.
        if(rtv.handle && runtime->get_device()->get_resource_from_view(rtv)!=runtime->get_current_back_buffer())return;
        scene_resume_pending=nullptr;
        NativeScene(runtime,rtv,ngx_host::effects_stage,reshade::api::resource_usage::render_target,"reshade_begin_effects",true);
    } else NativeScene(runtime,rtv,ngx_host::present_stage,reshade::api::resource_usage::render_target,"reshade_begin_effects",true);
}
void CompleteScene(reshade::api::effect_runtime* runtime) {
    if(twmn_source_presentation::OwnsScene(static_cast<HWND>(runtime->get_hwnd())))return;
    std::scoped_lock lifecycle_lock(ngx_source::lifecycle_mutex);
    if(scene_resume_pending!=runtime)return;
    // ReShade publicly skips begin_effects while loading or with no techniques.
    // Reaching its overlay proves this frame's FX boundary has been skipped;
    // complete the paused native Present before any panel/UI request.
    scene_resume_pending=nullptr;
    NativeScene(runtime,{},ngx_host::effects_stage,reshade::api::resource_usage::present,"reshade_overlay_without_source_effects");
}
void LogicalPresent(HWND window,ID3D12CommandQueue* application_queue,ID3D12Resource* color,std::uint64_t frame) {
    if(continuation::enabled)continuation::Retire();
    std::scoped_lock lock(ngx_source::lifecycle_mutex);
    if(!source_window || source_window==window)UpdateGameNgxActivity();
    if(!normal_startup || !ui_enabled || close_requested || processing_failed || !normal_error.empty() || !ngx_source::lane_count)return;
    reshade::api::effect_runtime* runtime=nullptr;
    {std::scoped_lock states_lock(swapchain_mutex);runtime=source_presentations.RuntimeFor(window,reshade::api::device_api::d3d12);}
    if(!runtime)return;
    try {
        const auto display_frame=source_frames.BeginLogicalFrame();
        Microsoft::WRL::ComPtr<ID3D12CommandQueue> native;
        if(SUCCEEDED(application_queue->QueryInterface(continuation::unwrapped_object,reinterpret_cast<void**>(native.GetAddressOf()))) && native)application_queue=native.Get();
        auto input=reshade_source::Observe(runtime);input.color={reinterpret_cast<std::uint64_t>(color)};
        const bool optional_scene_stopped=twinmeleon::downstream_replay::publishing() &&
            twinmeleon::downstream_replay::failure_context::stopped.load(std::memory_order_acquire);
        if(!optional_scene_stopped) {
            for(const auto stage:{ngx_host::present_stage,ngx_host::effects_stage}) {
                reshade_source::ProcessScene(runtime,input,stage,reshade::api::resource_usage::present,
                    "application_present_before_fg",false,display_frame,application_queue);
            }
            if(twinmeleon::downstream_replay::publishing()) {
                twinmeleon::downstream_replay::finish(application_queue,color,twinmeleon::downstream_replay::final_boundary::application_present);
                twinmeleon::downstream_replay::complete_presentation();
            }
        }
        scene_resume_pending=nullptr;
        if(ngx_source::session && ngx_source::session->has_completed) {
            const auto& sources=ngx_source::session->frame_outputs.early_sources;
            ngx_source::session->frame_outputs.seal_display_frame(display_frame,std::max(sources[0],sources[1]));
            if(ngx_source::native_ui)ngx_source::ui_presenter.PresentFrame(display_frame);
        }
        PublishOverlayFrame(runtime);
        static ULONGLONG last_report=0;
        static unsigned reported_deferred_ui=0;
        const auto now=GetTickCount64();
        const auto deferred_ui=twmn_source_fg::Get().deferred_ui.load(std::memory_order_relaxed);
        if(!last_report || ((twmn_source_fg::Get().diagnostic || deferred_ui!=reported_deferred_ui) && now-last_report>=10000)) {
            reported_deferred_ui=deferred_ui;
            last_report=now;UINT physical=0;
            const auto result=reinterpret_cast<IDXGISwapChain*>(runtime->get_native())->GetLastPresentCount(&physical);
            unsigned callbacks=0;{std::scoped_lock states_lock(swapchain_mutex);callbacks=present_frame;}
            Write("source_frame_generation",",\"operation\":\"application_present_before_fg\",\"application_presents\":"+std::to_string(frame)+
                ",\"display_frame\":"+std::to_string(display_frame)+
                ",\"physical_callbacks\":"+std::to_string(callbacks)+",\"physical_presents\":"+std::to_string(physical)+
                ",\"present_count_result\":"+std::to_string(static_cast<unsigned>(result))+
                ",\"source_calls\":"+std::to_string(source_calls.load())+
                ",\"deferred_ui_callbacks\":"+std::to_string(deferred_ui)+
                ",\"deferred_management_overlay\":"+std::to_string(twmn_source_fg::Get().deferred_by_phase[0].load())+
                ",\"deferred_publication\":"+std::to_string(twmn_source_fg::Get().deferred_by_phase[1].load())+
                ",\"deferred_source_overlay\":"+std::to_string(twmn_source_fg::Get().deferred_by_phase[2].load())+
                ",\"deferred_overlay_drawn\":"+std::to_string(twmn_source_fg::Get().deferred_overlay_drawn.load())+
                ",\"deferred_overlay_missed\":"+std::to_string(twmn_source_fg::Get().deferred_overlay_missed.load()));
        }
    }catch(const twinmeleon::downstream_replay::frame_unavailable& error){ReportAudienceFrameUnavailable("optional application audience frame",error.what());}
    catch(const ngx_host::HostFailure& error){HostFailed("Application Present source/host boundary",error);}
    catch(const std::runtime_error& error){normal_error=error.what();Write("observer_error",",\"operation\":\"application Present source/host boundary\",\"detail\":"+JsonString(error.what()));}
}
void DestroyRuntime(reshade::api::effect_runtime* runtime) {
    ngx_presentation_frame::frames.forget_runtime(reinterpret_cast<uint64_t>(runtime));
    std::scoped_lock lifecycle_lock(ngx_source::lifecycle_mutex);
    reshade_source::RetireIndependentCommands(runtime);
    {std::scoped_lock lock(swapchain_mutex);source_presentations.runtimes.erase(runtime);}
    Write("runtime_destroy",",\"api\":"+std::to_string(static_cast<unsigned>(runtime->get_device()->get_api()))+",\"hwnd\":"+std::to_string(reinterpret_cast<uintptr_t>(runtime->get_hwnd()))+",\"source_hwnd\":"+std::to_string(reinterpret_cast<uintptr_t>(source_window))+
        RuntimeLifecycleFields(runtime)+ngx_resource_audit::Stack(24));
    // The entry point owns the shared log until the last graphics device leaves.
    // Source hooks may still emit records between effect-runtime generations.
    if(!source_window || runtime->get_hwnd()!=source_window) return;
    // ReShade calls this after retiring its queue, outside DLL loader lock.
    ngx_source::Finish();
    if(manual) Write("source_close",",\"evaluations\":"+std::to_string(evaluations.load()));
    const bool had_session=ngx_source::session!=nullptr;
    RetireSession(runtime);
    if(close_requested && runtime->get_device()->get_api()==reshade::api::device_api::d3d12)
        twinmeleon::downstream_replay::retire_device(reinterpret_cast<ID3D12Device*>(runtime->get_device()->get_native()));
    if(had_session) { if(!ngx_source::asynchronous_startup)++ngx_host::transport_generation; Write("runtime_session_retired",",\"next_generation\":"+std::to_string(ngx_host::transport_generation)); }
    if(normal_startup) Write("stop",",\"operation\":\"runtime teardown\"");
}
void Screenshot(reshade::api::effect_runtime* runtime) {
    const auto api=runtime->get_device()->get_api();
    if(api==reshade::api::device_api::d3d12)twinmeleon::downstream_replay::diagnostic_present_boundary(true);
    if(!snapshot_requested || snapshot_done || processing_failed || (!normal_startup && evaluations.load()<capture_evaluations) || (api!=reshade::api::device_api::d3d12 && api!=reshade::api::device_api::d3d11)) return;
    if(GetTickCount64()-capture_start_tick<snapshot_after_ms) return;
    snapshot_done=true;
    try {
        std::vector<wchar_t> path(32768);
        const auto length=GetEnvironmentVariableW(L"TWINMELEON_NGX_SNAPSHOT",path.data(),static_cast<DWORD>(path.size()));
        if(!length || length>=path.size()) throw std::runtime_error("Invalid snapshot path");
        const auto bytes=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,path.data(),static_cast<int>(length),nullptr,0,nullptr,nullptr);
        if(!bytes) throw std::runtime_error("Snapshot path UTF-8 encoding failed");
        std::string filename(bytes,'\0'); WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,path.data(),static_cast<int>(length),filename.data(),bytes,nullptr,nullptr);
        const auto desc=runtime->get_device()->get_resource_desc(runtime->get_current_back_buffer());
        const auto format=desc.texture.format;
        const auto color_space=ScreenshotColorSpace(runtime);
        const bool bgra=format==reshade::api::format::b8g8r8a8_unorm || format==reshade::api::format::b8g8r8a8_unorm_srgb;
        const bool packed10=format==reshade::api::format::r10g10b10a2_unorm;
        if(!bgra && !packed10 && format!=reshade::api::format::r8g8b8a8_unorm && format!=reshade::api::format::r8g8b8a8_unorm_srgb) throw std::runtime_error("Unsupported screenshot format="+std::to_string(static_cast<unsigned>(format)));
        if(color_space!=reshade::api::color_space::srgb) throw std::runtime_error("SDR screenshot requires observed sRGB color space; actual="+std::to_string(static_cast<unsigned>(color_space)));
        const auto width=desc.texture.width,height=desc.texture.height;
        if(ngx_source::native_ui) {
            auto queue=runtime->get_command_queue(); queue->flush_immediate_command_list();
            if(api==reshade::api::device_api::d3d11)filename=input_probe::SnapshotSurface11(reinterpret_cast<ID3D11Device*>(runtime->get_device()->get_native()),reinterpret_cast<ID3D11DeviceContext*>(queue->get_native()),reinterpret_cast<ID3D11Texture2D*>(runtime->get_current_back_buffer().handle),filename.c_str());
            else filename=input_probe::SnapshotSurface(reinterpret_cast<ID3D12Device*>(runtime->get_device()->get_native()),reinterpret_cast<ID3D12CommandQueue*>(queue->get_native()),reinterpret_cast<ID3D12Resource*>(runtime->get_current_back_buffer().handle),D3D12_RESOURCE_STATE_PRESENT,filename.c_str(),[]{return ngx_host::Remaining(ngx_source::deadline);});
        } else {
        std::vector<unsigned char> pixels(static_cast<size_t>(width)*height*4);
        if(!runtime->capture_screenshot(pixels.data())) throw std::runtime_error("ReShade final surface capture failed");
        if(packed10) for(size_t i=0;i<pixels.size();i+=4) {
            uint32_t value; std::memcpy(&value,pixels.data()+i,4);
            const auto quantize=[](uint32_t channel){return static_cast<unsigned char>((channel*255+511)/1023);};
            pixels[i]=quantize((value>>20)&1023); pixels[i+1]=quantize((value>>10)&1023);
            pixels[i+2]=quantize(value&1023); pixels[i+3]=static_cast<unsigned char>((value>>30)*85);
        } else if(!bgra) for(size_t i=0;i<pixels.size();i+=4) std::swap(pixels[i],pixels[i+2]);
        filename=diagnostic_image_encoder::EncodeDiagnosticImage(filename.c_str(),width,height,pixels.data());
        }
        if(continuation::enabled && !normal_startup && api==reshade::api::device_api::d3d12) continuation::Retire();
        const auto* image_extension=std::strrchr(filename.c_str(),'.');
        const int image_quality=_stricmp(image_extension,".png")==0 ? 0 : _stricmp(image_extension,".webp")==0 ? 85 : 90;
        Write("snapshot",",\"width\":"+std::to_string(width)+",\"height\":"+std::to_string(height)+",\"evaluation\":"+std::to_string(evaluations.load())+",\"source_calls\":"+std::to_string(source_calls.load())+",\"quality\":"+std::to_string(image_quality)+",\"format\":"+std::to_string(static_cast<unsigned>(format))+",\"color_space\":"+std::to_string(static_cast<unsigned>(color_space))+",\"conversion\":"+JsonString(packed10 ? "SDR 10-bit UNORM to 8-bit quantization" : "SDR channel ordering")+",\"gui_included\":"+(ngx_source::native_ui?"true":"false")+",\"surface\":\"ReShade final back buffer\",\"path\":"+JsonString(filename));
    } catch(const std::runtime_error& error) { Write("observer_error",",\"operation\":\"final surface screenshot\",\"detail\":"+JsonString(error.what())); processing_failed=true; }
}
#include "lane_status.inl"
void CommitDisplaySettings(const ngx_source::DisplaySettings& settings) {
    std::scoped_lock display_lock(ngx_source::display_mutex);ngx_source::display=settings;
}
void DrawUnifiedPage(reshade::api::effect_runtime* runtime,twinmeleon::ui::page page,twinmeleon::ui::panel_widgets& ui,twinmeleon::ui::panel_state& preferences,ngx_source::DisplaySettings& settings,twinmeleon::ui::layout& layoutValue,bool& changed) {
    auto& panel=preferences;
    auto available=[](auto value){return value!=twinmeleon::ui::layout::follow;};
    auto perform=[&](auto action){try{action();}catch(const std::runtime_error& error){environment_panel.status=ngx_environment::ActionError(error,panel.chinese);Write("ui_action_failed",",\"detail\":"+JsonString(error.what()));}};

        using namespace twinmeleon::ui;
        if(!normal_error.empty()) {
            ui.help(panel.chinese?"插件会话出现错误。下方保留原始诊断；请同时提供本次诊断目录。":"Plugin session failed. Original diagnostic follows; include this run's diagnostic directory when reporting.",true);
            ui.attached_help(normal_error,true);
            if(!ngx_managed::log_directory.empty())ui.attached_help(input_probe::Utf8(ngx_managed::log_directory.native()));
        }
        if(page==page::compare) {
            const auto outputs=OutputStatusLocked();
            if(ImGui::BeginTable("lanes",2,ImGuiTableFlags_SizingStretchSame)) {
            for(unsigned slot=0;slot<2;++slot) {
                ImGui::TableNextColumn();
                ImGui::PushID(static_cast<int>(slot));
                const auto& selected=pending_session?*pending_session:ngx_managed::selection;
                const auto lane=normal_startup?selected.Index(slot):slot<ngx_source::lane_count?static_cast<int>(slot):-1;
                const auto label=lane<0?std::string(ui.tr(text::none)):normal_startup?selected.lanes[lane].label:std::string("Plugin ")+char('A'+slot);
                const auto indicator=LaneIndicator(outputs,slot,ImGui::GetTime());
                const auto transport_lane=normal_startup?slot:static_cast<unsigned>(lane);
                ui.status_description(ui.tr(slot?text::bTitle:text::aTitle),label,indicator,lane_accent_color(slot!=0),[&]{
                    const bool editing=ui.label_caption(slot);
                    const bool switching=(selection_changes&(1u<<slot))!=0;
                    const bool starting=ui_enabled && !switching && ngx_source::startup.LaneBusy(transport_lane);
                    const bool overlay_ready=ui_enabled && !switching && !starting && ngx_source::ui_presenter.Ready(transport_lane);
                    if(lane>=0) {
                        const auto hint=!ui_enabled?tips::frontNoOverlay:switching?tips::frontSwitching:starting?tips::frontStarting:tips::frontWaiting;
                        const auto unavailable=ui.disabled(!overlay_ready,ui.tr(hint));
                        if(ui.button("front",ui.tr(text::front), ui.tr(twinmeleon::ui::tips::front)))ngx_source::game_input.Front(transport_lane,true);
                    }
                    return editing;
                });
                ImGui::PopID();
            }
            ImGui::EndTable();}
            for(unsigned slot=0;slot<2;++slot) {
                const auto player=outputs.state(slot),audience=outputs.state(slot,true);
                for(unsigned target=0;target<2;++target) {
                    const bool same=audience==player && player!=lane_output_state::error;
                    if(target && (!ngx_source::audience_enabled || same))continue;
                    const auto value=target?audience:player;
                    if(!lane_output_notice(value))continue;
                    const bool both=!target && ngx_source::audience_enabled && same;
                    const char* targets=panel.chinese?(both?"玩家与观众画面":target?"观众画面":"玩家画面"):
                        (both?"Player and audience images":target?"Audience image":"Player image");
                    std::string message=std::string(ui.tr(slot?text::bTitle:text::aTitle))+" · "+targets+" · "+lane_output_text(value,panel.chinese);
                    if(lane_output_fallback(value))message+=panel.chinese?"，正在显示原生画面。":". Showing the native image.";
                    ui.wrapped_text(message,lane_indicator_color({value}));
                    if(value==lane_output_state::error) {
                        const auto detail=OutputStatusDetail(slot,target!=0);
                        if(!detail.empty())ui.attached_help(detail,true);
                    } else if(value==lane_output_state::no_image)
                        ui.attached_help(panel.chinese?"Twinmeleon 已收到输入，但尚未取得此路的有效画面。":"Twinmeleon received input but has not obtained a valid image from this lane.",true);
                }
            }
            if(!ngx_source::lane_count) {ui.help(panel.chinese?"原始画面 · 尚未加载插件":"Original image · No plugin loaded");if(ui.button("choose",ui.tr(text::plugins), ui.tr(twinmeleon::ui::tips::openPlugins)))panel.selected=page::plugins;return;}
            const char* names[]={"A vs. B","A vs. native","Native vs. B"};const char* chinese[]={"A 与 B","A 与原生","原生与 B"};
            ui.field("pair-field",ui.tr(text::objects),ui.tr(twinmeleon::ui::tips::comparisonPair), [&]{ui.combo("pair",panel.chinese?chinese[settings.pair]:names[settings.pair],ui.tr(twinmeleon::ui::tips::comparisonPair), [&]{for(unsigned i=0;i<3;++i){if(normal_startup && ngx_managed::selection.lanes.size()==1 && i!=ngx_managed::selection.lanes[0].slot+1)continue;if(!normal_startup && ngx_source::lane_count<2 && i!=ngx_source::lane_slots[0]+1)continue;ImGui::PushID(static_cast<int>(i));if(ui.choice("value",panel.chinese?chinese[i]:names[i],ui.tr(twinmeleon::ui::tips::comparisonPair), settings.pair==i)){settings.pair=i;changed=true;ImGui::CloseCurrentPopup();}ImGui::PopID();}});});
            {
                auto target=ngx_source::game_input.KeyboardTarget();
                if(ui.plugin_keyboard_input(target))ngx_source::game_input.KeyboardTarget(target);
            }
            if(ui.checkbox("display-labels",panel.chinese?"显示标签":"Show labels",ui.tr(twinmeleon::ui::tips::displayLabels), panel.labels.display))panel.config(true);
            changed|=ui.layouts(panel.compare,layoutValue,available);
            const auto previous=settings.wipe;changed|=ui.wipe_control("wipe",settings.wipe);
            if(previous!=settings.wipe)Write("wipe_widget",",\"previous\":"+std::to_string(previous)+",\"value\":"+std::to_string(settings.wipe));
            ui.wipe_help();
            const auto surface=runtime->get_device()->get_resource_desc(runtime->get_current_back_buffer());
            const float aspect=surface.texture.height?static_cast<float>(surface.texture.width)/surface.texture.height:0.0F;
            changed|=ui.crop_control("crop-center",display_for(layoutValue),aspect);settings.crop=panel.crop_position;ui.crop_help();
        } else if(page==page::plugins) {
            if(!normal_startup) {ui.help(panel.chinese?"当前是有限诊断会话；使用正常入口管理插件。":"Plugin selection is available through the normal startup entry.");return;}
            ui.page_modal(ngx_workspace::change.Active()||pending_session.has_value()||plugin_catalog.Busy(),[&]{
            for(unsigned lane=0;lane<2;++lane){
                ImGui::PushID(static_cast<int>(lane));auto& selected=lane?environment_panel.b:environment_panel.a;
                const auto found=std::find_if(environment_panel.entries.begin(),environment_panel.entries.end(),[&](const auto& e){return e.id==selected;});
                const auto previous_selection=selected;
                ui.field("lane-field",ui.tr(lane?text::bTitle:text::aTitle),ui.tr(twinmeleon::ui::tips::environment), [&]{ui.combo("environment",selected.empty()?ui.tr(text::none):found==environment_panel.entries.end()?selected:found->label,ui.tr(twinmeleon::ui::tips::environment), [&]{
                    if(ui.choice("none",ui.tr(text::none),ui.tr(twinmeleon::ui::tips::noEnvironment), selected.empty())){selected.clear();ImGui::CloseCurrentPopup();}
                    for(const auto& entry:environment_panel.entries){if(!ngx_environment::CanChooseEnvironment(entry))continue;ImGui::PushID(entry.id.c_str());if(ui.choice("environment",entry.label,ui.tr(twinmeleon::ui::tips::environment), selected==entry.id)){selected=entry.id;ImGui::CloseCurrentPopup();}ImGui::PopID();}
                });});
                if(!LaneError(lane).empty()) {
                    ui.attached_help(panel.chinese?"此路插件加载错误。已保留选择，可重新选择插件或修复其文件。":
                        "This lane's plugin could not be loaded. Its selection is retained; choose another plugin or repair its files.",true);
                    ui.attached_help(LaneError(lane),true);
                }
                if(selected!=previous_selection)environment_panel.startup_entry[lane].clear();
                ImGui::PopID();
            }
            ui.attached_help(ui.tr(text::laneConfig));
            ui.attached_help(ui.tr(text::skip));
            const auto actions=ImGui::GetCursorScreenPos();const float action_width=ui.layout_button_width();
            if(ui.button("apply",ui.tr(text::apply),ui.tr(twinmeleon::ui::tips::apply), ImVec2(action_width,panel_widgets::control_height),true)){perform([&]{ApplyPanelSelection();environment_panel.status.clear();});}
            ImGui::SameLine(0,0);ImGui::SetCursorScreenPos(ImVec2(actions.x+2*(action_width+ImGui::GetStyle().ItemSpacing.x),actions.y));
            if(ui.button("unload",ui.tr(text::unload),ui.tr(twinmeleon::ui::tips::unload), ImVec2(action_width,panel_widgets::control_height),true,true)){perform([&]{ApplyUserSelection(ngx_environment::Select(ngx_managed::selection.workspace,"","",{},environment_panel.synchronous_startup));environment_panel.a.clear();environment_panel.b.clear();});}
            ui.title_actions("workspace-actions",ui.tr(text::workspace),3,[&]{
                if(ui.icon_button("scan",panel_widgets::icon::refresh,ui.tr(tips::scanEnvironments)))perform([&]{plugin_catalog.Scan();environment_panel.status.clear();});
                ImGui::SameLine();if(ui.icon_button("open",panel_widgets::icon::folder,ui.tr(tips::openWorkspace)))perform([&]{
                    Sleep(500);const auto opened=reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr,L"open",ngx_managed::selection.workspace.c_str(),nullptr,nullptr,SW_SHOWNORMAL));
                    if(opened<=32)throw std::runtime_error("Open workspace folder win32="+std::to_string(opened));
                });
                ImGui::SameLine();if(ui.icon_button("change",panel_widgets::icon::edit,ui.tr(text::changeDirHelp)))perform([&]{ngx_workspace::change.status.clear();ngx_workspace::change.status_zh.clear();ngx_workspace::change.picker.start(ngx_managed::selection.workspace);});
            },plugin_catalog.Busy()||pending_session.has_value()||ngx_workspace::change.Busy()?(panel.chinese?"载入中...":"Loading..."):"");
            ui.single_line("workspace-path",input_probe::Utf8(ngx_managed::selection.workspace.native()));
            perform([&]{plugin_catalog.Draw(environment_panel,ui,panel.chinese,source_window,
                RunningEnvironmentCompatibility(plugin_catalog.settings.visible || plugin_catalog.settings.requested?plugin_catalog.settings.id:std::string_view{}));});
            ui.checkbox("synchronous-startup",ui.tr(text::synchronousStartup),ui.tr(twinmeleon::ui::text::synchronousStartupHelp), environment_panel.synchronous_startup);
            if(ImGui::IsItemHovered())ui.tooltip(ui.tr(text::synchronousStartupHelp));
            if(!ngx_workspace::change.Active()&&!ngx_workspace::change.status.empty())ui.help(panel.chinese?ngx_workspace::change.status_zh:ngx_workspace::change.status,ngx_workspace::change.status_warning);
            if(!environment_panel.status.empty())ui.help(environment_panel.status,true);
            if(!ngx_managed::log_directory.empty()) {
                ui.title_actions("log-actions",ui.tr(text::logDirectory),1,[&]{if(ui.icon_button("diagnostics",panel_widgets::icon::folder,ui.tr(tips::openLogs)))perform([&]{
                    Sleep(500);
                    const auto result=reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr,L"open",ngx_managed::log_directory.c_str(),nullptr,nullptr,SW_SHOWNORMAL));
                    if(result<=32)throw std::runtime_error("Open diagnostic directory failed: "+std::to_string(result));
                });});
                ui.single_line("log-path",input_probe::Utf8(ngx_managed::log_directory.native()));
            }
            });
        }
}

void DrawPanel(reshade::api::effect_runtime* runtime) {
    const twinmeleon::ui::dual_nr_ui_frame source_frame(runtime,twinmeleon::ui::dual_nr_ui_phase::source_overlay);
    if(!source_frame){ngx_source::ui_presenter.DrawCompleted();return;}
    std::scoped_lock lifecycle_lock(ngx_source::lifecycle_mutex);
    CompleteScene(runtime);
    if(close_requested)return;
    for(unsigned lane=0;lane<2;++lane)if((failed_lane_retirement&(1u<<lane)) && ngx_source::session && !ngx_source::startup.LaneBusy(lane)) {
        ngx_source::ui_presenter.DetachLane(lane);ngx_source::startup.RetireLane(lane);failed_lane_retirement&=~(1u<<lane);
    }
    if(failed_session_retirement) {
        RetireSession(runtime);ngx_source::lane_count=0;failed_session_retirement=false;
        Write("failed_session_retired",",\"native_pipeline_continues\":true");
    }
    if(normal_startup && !normal_error.empty()) {
        // Configuration errors are visible, never retried as readiness delays.
    } else if(normal_startup && pending_session) {
        try { ApplyPendingSession(runtime); }
        catch(const std::runtime_error& error) { pending_session.reset(); normal_error=error.what(); Write("observer_error",",\"operation\":\"session retirement\",\"detail\":"+JsonString(normal_error)); }
    }
    if(normal_startup && !close_requested) {
        try {PollWorkspaceChange();}
        catch(const std::runtime_error& error){WorkspaceStatus(std::string("Workspace change failed: ")+error.what());}
        try {PollPluginEnvironments();}
        catch(const std::runtime_error& error){plugin_catalog.delete_pending.clear();plugin_catalog.delete_retiring=false;environment_panel.status=error.what();Write("plugin_environment_failed",",\"detail\":"+JsonString(error.what()));}
    }
    unsigned game_frame=0;
    const auto runtime_window=runtime->get_hwnd();
    const auto runtime_native=runtime->get_native();
    {
        std::scoped_lock lock(swapchain_mutex);
        for(const auto& [swapchain,state]:present_states)if((!source_window || source_window==runtime_window) && source_presentations.Matches(swapchain,runtime_native)){game_frame=state.frame;break;}
    }
    try { if(ui_enabled && ngx_source::native_ui && !close_requested && normal_error.empty()  ) { ngx_source::game_input.lane_available=&ngx_source::NativeInputLaneAvailable; ngx_source::game_input.panel_open=&ngx_source::NativePanelOpen; ngx_source::game_input.overlay_ready=&ngx_source::NativeOverlayReady; ngx_source::ui_presenter.Update(runtime,game_frame,!twmn_source_presentation::OwnsScene(static_cast<HWND>(runtime->get_hwnd()))); ngx_source::game_input.hit_test=&ngx_source::HitNativeUi; ngx_source::game_input.local_panel_input=&ngx_source::OwnPanelInput; ngx_source::ui_presenter.Draw(game_frame); } }
    catch(const ngx_host::HostFailure& error) { if(normal_startup)HostFailed("NGX native UI",error);else throw; }
    catch(const std::runtime_error& error) { Write("observer_error",",\"operation\":\"NGX native UI\",\"detail\":"+JsonString(error.what())); throw; }
    if(normal_startup && normal_error.empty()) {
        try {ExerciseSession(game_frame);}
        catch(const std::runtime_error& error){Write("observer_error",",\"operation\":\"session exercise\",\"detail\":"+JsonString(error.what()));throw;}
    }
    (void)OutputStatusLocked();
}
}

void twinmeleon::ui::observe_dual_panel_input(reshade::api::effect_runtime*,const panel_input_lifecycle& input,bool visible,bool binding) {
    ObservePanelInput(input,visible,binding);
}
void twinmeleon::ui::reserve_dual_panel_shortcut(unsigned key,unsigned modifiers) {
    std::scoped_lock lock(ngx_source::game_input.mutex);
    ngx_source::game_input.keyboard.reserve_shortcut(key,modifiers);
}
bool twinmeleon::ui::completed_dual_nr_divider(reshade::api::effect_runtime* runtime,float* position,std::uint64_t* frame) {
    std::scoped_lock lifecycle_lock(ngx_source::lifecycle_mutex);
    if(close_requested || !ngx_source::replace_evaluation || !ngx_source::lane_count || !ngx_source::session || !ngx_source::pair_frame.load()) return false;
    if(source_window && runtime->get_hwnd()!=source_window) return false;
    const auto presented=twmn_source_presentation::OwnsScene(static_cast<HWND>(runtime->get_hwnd()))?std::nullopt:
        ngx_presentation_frame::frames.presented_runtime(reinterpret_cast<uint64_t>(runtime));
    const auto& settings=presented?presented->display:ngx_source::session->completed_display;
    const float split=settings.animation.valid?settings.animation.divider:ngx_source::DisplayMode(settings.mode)==twinmeleon::display_mode::wipe?settings.wipe:-1;
    if(!settings.divider || split<=0 || split>=1) return false;
    *position=split;
    *frame=presented?presented->sequence:ngx_source::pair_frame.load();
    if(twmn_diagnostics::Detailed()) Write("final_divider_settings",",\"evaluation\":"+std::to_string(*frame)+",\"wipe\":"+std::to_string(*position));
    return true;
}
#include "audience_output.inl"
bool twinmeleon::ui::dual_nr_overlay_view(std::uint64_t id) {
    for(auto view:ngx_source::ui_presenter.views)if(view.handle==id)return true;
    for(auto view:ngx_source::ui_presenter.badge_views)if(view.handle==id)return true;
    return false;
}
namespace {
twinmeleon::ui::dual_nr_overlay_frame OverlayFrameLocked(reshade::api::effect_runtime* runtime) {
    twinmeleon::ui::dual_nr_overlay_frame result;
    if(source_window && runtime->get_hwnd()!=source_window)return result;
    result.outputs=OutputStatusLocked();
    result.has_frame=ui_enabled&&!close_requested;
    std::scoped_lock display_lock(ngx_source::display_mutex);const auto& requested=ngx_source::display;
    unsigned target_pair=requested.pair;
    if(pending_session)target_pair=ngx_source::ComparisonAfterSelection(requested.pair,ngx_managed::selection.lanes.size(),
        pending_session->lanes.size(),pending_session->lanes.empty()?0:pending_session->lanes[0].slot);
    const auto presented=twmn_source_presentation::OwnsScene(static_cast<HWND>(runtime->get_hwnd()))?std::nullopt:
        ngx_presentation_frame::frames.presented_runtime(reinterpret_cast<uint64_t>(runtime));
    const auto* completed=ngx_source::replace_evaluation && ngx_source::session && ngx_source::pair_frame.load() && !processing_failed
        ?presented?&presented->display:&ngx_source::session->completed_display:nullptr;
    const auto visible=twinmeleon::comparison_plugin_mask(target_pair,3u);
    const bool changing=((selection_changes|result.outputs.preparing)&visible)!=0;
    const auto& settings=ngx_source::ComparisonLabelDisplay(requested,completed,target_pair,changing);
    const bool use_completed=&settings==completed;
    result.mode=ngx_source::DisplayMode(settings.mode);result.wipe=settings.wipe;result.pair=target_pair;
    if(use_completed)result.animation=settings.animation;
    static unsigned previous_pair=UINT_MAX,previous_selected=UINT_MAX,previous_preparing=UINT_MAX,previous_completed=UINT_MAX;
    if(previous_pair!=target_pair || previous_selected!=result.outputs.selected ||
       previous_preparing!=result.outputs.preparing || previous_completed!=static_cast<unsigned>(use_completed)) {
        Write("comparison_label_context",",\"target_pair\":"+std::to_string(target_pair)+",\"completed_pair\":"+
            (completed?std::to_string(completed->pair):"null")+",\"selected_slots\":"+std::to_string(result.outputs.selected)+
            ",\"preparing_slots\":"+std::to_string(result.outputs.preparing)+",\"use_completed\":"+(use_completed?"true":"false"));
        previous_pair=target_pair;previous_selected=result.outputs.selected;previous_preparing=result.outputs.preparing;previous_completed=use_completed;
    }
    return result;
}
void PublishOverlayFrame(reshade::api::effect_runtime* runtime) {
    completed_overlay.publish(runtime,OverlayFrameLocked(runtime));
}
}
bool twinmeleon::ui::game_ngx_running() noexcept {return ngx_status_running.load(std::memory_order_relaxed);}

twinmeleon::ui::dual_nr_comparison_labels twinmeleon::ui::read_dual_nr_comparison_labels(reshade::api::effect_runtime* runtime) {
    std::scoped_lock lock(ngx_source::lifecycle_mutex);
    dual_nr_comparison_labels result;
    if(source_window && runtime->get_hwnd()!=source_window)return result;
    static_cast<dual_nr_overlay_frame&>(result)=OverlayFrameLocked(runtime);
    // Plugin identity follows the saved selection even while hosts retire.
    const auto& selected=pending_session && ui_enabled?*pending_session:
        normal_startup && saved_selection?*saved_selection:pending_session?*pending_session:ngx_managed::selection;
    for(unsigned slot=0;slot<2;++slot)if(const auto lane=selected.Index(slot);lane>=0)
        result.identities[slot]=selected.lanes[lane].id;
    return result;
}
twinmeleon::ui::dual_nr_overlay_frame twinmeleon::ui::read_dual_nr_overlay_frame(reshade::api::effect_runtime* runtime) {
    if(twmn_source_presentation::OwnsScene(static_cast<HWND>(runtime->get_hwnd())))return completed_overlay.read(runtime);
    std::scoped_lock lock(ngx_source::lifecycle_mutex);return OverlayFrameLocked(runtime);
}
twinmeleon::ui::dual_nr_overlay_frame twinmeleon::ui::read_completed_dual_nr_overlay_frame(reshade::api::effect_runtime* runtime) {
    return completed_overlay.read(runtime);
}
void twinmeleon::ui::report_deferred_dual_nr_overlay(bool rendered) {
    auto& state=twmn_source_fg::Get();
    (rendered?state.deferred_overlay_drawn:state.deferred_overlay_missed).fetch_add(1,std::memory_order_relaxed);
}
void twinmeleon::ui::complete_dual_nr_post_effects(reshade::api::effect_runtime* runtime) {
    if(twmn_source_presentation::OwnsScene(static_cast<HWND>(runtime->get_hwnd())))return;
    auto* queue=runtime->get_command_queue();queue->flush_immediate_command_list();
    twinmeleon::downstream_replay::finish(reinterpret_cast<ID3D12CommandQueue*>(queue->get_native()),
        reinterpret_cast<ID3D12Resource*>(runtime->get_current_back_buffer().handle));
    twinmeleon::downstream_replay::complete_presentation();
}
void twinmeleon::ui::generate_dual_nr_audience_frame(reshade::api::effect_runtime* runtime,
    ID3D11DeviceContext* context,ID3D11Texture2D* composite,bool full_sbs) {
    if(!twmn_audience_fg::Requested() || !full_sbs || twmn_audience_fg::generation_failed)return;
    std::scoped_lock lifecycle_lock(ngx_source::lifecycle_mutex);
    if(!ngx_source::session || (source_window && runtime->get_hwnd()!=source_window))return;
    auto& session=*ngx_source::session;const auto& input=session.audience_fg_input;
    if(!input.source || !input.constants_serial || !input.depth || !input.motion || !twmn_audience_fg::native_api)return;
    const auto& pair=session.audience.pair;
    if(pair.a_source_sequence!=input.source || pair.b_source_sequence!=input.source)return;
    if(!twmn_audience_fg::HasCameraMotion(input.constants)) {
        static bool reported=false;
        if(!reported){reported=true;Write("audience_fg_error",",\"operation\":\"input_contract\",\"detail\":\"Prototype requires observed two-dimensional vectors including camera motion\"");}
        return;
    }
    try {
        const twinmeleon::downstream_replay::native_evaluation_scope own_audience_generation;
        D3D11_TEXTURE2D_DESC desc{};composite->GetDesc(&desc);
        auto& pipeline=twmn_audience_fg::pipeline;
        if(pipeline && !pipeline->SameShape(desc.Width,desc.Height,input.native_queue.Get()))twmn_audience_fg::ResetPipeline();
        if(!pipeline){Microsoft::WRL::ComPtr<ID3D11Device> device;context->GetDevice(&device);
            pipeline=std::make_unique<twmn_audience_fg::Pipeline>(session.device.Get(),input.native_queue.Get(),device.Get(),desc.Width,desc.Height);}
        auto mapped=input;mapped.view_width=desc.Width/2;mapped.view_height=desc.Height;
        pipeline->Generate(mapped,context,composite);
    // Existing owned GPU helpers also report HRESULT/shader failures through
    // runtime_error. This boundary belongs entirely to optional generation.
    } catch(const std::runtime_error& error) {
        Write("audience_fg_error",",\"operation\":\"independent_generation\",\"detail\":"+JsonString(error.what())+
            ",\"action\":\"stop_optional_audience_generator_preserve_original_stream\"");
        twmn_audience_fg::generation_failed=true;twmn_audience_fg::ResetPipeline();
    }
}
twinmeleon::ui::dual_nr_startup_state twinmeleon::ui::read_dual_nr_startup(reshade::api::effect_runtime* runtime,double seconds) {
    std::scoped_lock lifecycle_lock(ngx_source::lifecycle_mutex);
    dual_nr_startup_state result;
    if(source_window!=static_cast<HWND>(runtime->get_hwnd())) return result;
    const auto outputs=OutputStatusLocked();
    for(unsigned slot=0;slot<2;++slot)result.lanes[slot]=LaneIndicator(outputs,slot,seconds);
    if(!normal_startup || close_requested)return result;
    result.failed=outputs.failed!=0;
    result.preparing=outputs.preparing!=0;
    return result;
}

bool twinmeleon::ui::select_dual_nr_display_mode(reshade::api::effect_runtime* runtime,twinmeleon::display_mode mode) {
    std::scoped_lock lifecycle_lock(ngx_source::lifecycle_mutex);
    if(source_window!=static_cast<HWND>(runtime->get_hwnd()))return false;
    ngx_source::DisplaySettings settings;
    {std::scoped_lock display_lock(ngx_source::display_mutex);settings=ngx_source::display;}
    settings.mode=ngx_source::PrivateMode(mode);CommitDisplaySettings(settings);
    return true;
}
bool twinmeleon::ui::begin_dual_nr_ui_frame(reshade::api::effect_runtime* runtime,bool& locked,dual_nr_ui_phase phase) {
    locked=false;
    if(!twmn_source_presentation::OwnsScene(static_cast<HWND>(runtime->get_hwnd())))return true;
    if(ngx_source::lifecycle_mutex.try_lock()){locked=true;return true;}
    twmn_source_fg::Get().deferred_ui.fetch_add(1,std::memory_order_relaxed);
    twmn_source_fg::Get().deferred_by_phase[static_cast<unsigned>(phase)].fetch_add(1,std::memory_order_relaxed);
    return false;
}
void twinmeleon::ui::end_dual_nr_ui_frame(){ngx_source::lifecycle_mutex.unlock();}

unsigned twinmeleon::ui::draw_dual_nr_ui(reshade::api::effect_runtime* runtime,twinmeleon::ui::panel_state* preferences,twinmeleon::ui::panel_widgets* widgets,bool,bool* enabled,const dual_nr_ui_input* frame_input) {
    std::scoped_lock lifecycle_lock(ngx_source::lifecycle_mutex);
    if(runtime->get_device()->get_api()!=reshade::api::device_api::d3d12 && runtime->get_device()->get_api()!=reshade::api::device_api::d3d11) return UINT_MAX;
    if(ngx_workspace::change.Busy())*enabled=ui_enabled;

    ngx_source::badge_opacity=preferences->badge_opacity;
    ngx_source::badge_colors[0]=ImGui::ColorConvertFloat4ToU32(ImVec4(preferences->badge_a[0],preferences->badge_a[1],preferences->badge_a[2],1));
    ngx_source::badge_colors[1]=ImGui::ColorConvertFloat4ToU32(ImVec4(preferences->badge_b[0],preferences->badge_b[1],preferences->badge_b[2],1));
    if(!widgets) {
        const bool update_input=frame_input!=nullptr;
        const bool focused=update_input && frame_input->keyboard.focused();
        unsigned mode;
        {std::scoped_lock display_lock(ngx_source::display_mutex);mode=ngx_source::display.mode;}
        const bool crop_enabled=*enabled && preferences->hotkeys && focused &&
            !preferences->binding && !ImGui::GetIO().WantTextInput && (ngx_source::audience_enabled || twinmeleon::ui::cropped(twinmeleon::ui::layout_for(ngx_source::DisplayMode(mode))));
        if(update_input)preferences->update_crop(frame_input->keyboard,frame_input->delta_seconds,crop_enabled);
        {std::scoped_lock display_lock(ngx_source::display_mutex);ngx_source::display.crop=preferences->crop_position;}
        if(normal_startup && !pending_session && *enabled!=ui_enabled) {
            RequestMasterEnabled(*enabled);
        }
        static twinmeleon::wipe_motion_controller motion;
        if(update_input && (!focused || !preferences->hotkeys || preferences->binding || ImGui::GetIO().WantTextInput)){std::scoped_lock display_lock(ngx_source::display_mutex);motion.set_position(ngx_source::display.wipe);}
        // Source synchronization also runs after drawing to apply UI changes.
        // Only the pre-draw call consumes keyboard input for this frame.
        if(update_input) {
            const auto& keyboard=frame_input->keyboard;
            std::scoped_lock display_lock(ngx_source::display_mutex);
            // Divider appearance is independent of whether keyboard shortcuts are enabled.
            ngx_source::display.divider=preferences->divider_width!=0;
            if(*enabled && preferences->hotkeys && focused && !preferences->binding && !ImGui::GetIO().WantTextInput) {
            auto current=twinmeleon::ui::layout_for(ngx_source::DisplayMode(ngx_source::display.mode));
            auto available=[](auto value){return value!=twinmeleon::ui::layout::follow;};
            if(preferences->compare.cycle_key.pressed(keyboard)) {
                const auto before=current;current=preferences->compare.next(current,available);
                Write("layout_cycle_input",",\"runtime\":"+std::to_string(reinterpret_cast<uintptr_t>(runtime))+",\"window\":"+std::to_string(reinterpret_cast<uintptr_t>(runtime->get_hwnd()))+",\"evaluation\":"+std::to_string(evaluations.load())+",\"before\":"+std::to_string(static_cast<unsigned>(before))+",\"after\":"+std::to_string(static_cast<unsigned>(current))+",\"down\":"+(keyboard.is_key_down(preferences->compare.cycle_key.key)?"true":"false"));
            }
            for(unsigned i=0;i<preferences->compare.direct.size();++i)if(preferences->compare.direct[i].pressed(keyboard)&&available(static_cast<twinmeleon::ui::layout>(i)))current=static_cast<twinmeleon::ui::layout>(i);
            if(motion.position()!=ngx_source::display.wipe)motion.set_position(ngx_source::display.wipe);
            motion.set_acceleration_seconds(preferences->acceleration);motion.set_maximum_speed_percent_per_second(preferences->speed);
            twinmeleon::wipe_input_frame input;input.delta_seconds=frame_input->delta_seconds;input.left_key_down=keyboard.is_key_down(preferences->wipe_left.key);input.right_key_down=keyboard.is_key_down(preferences->wipe_right.key);input.left_down=preferences->wipe_left.down(keyboard);input.right_down=preferences->wipe_right.down(keyboard);input.left_pressed=preferences->wipe_left.pressed(keyboard);input.right_pressed=preferences->wipe_right.pressed(keyboard);
            const auto result=motion.update(input);if(result.changed)ngx_source::display.wipe=result.position;if(input.left_down||input.right_down)current=twinmeleon::ui::layout::wipe;
            ngx_source::display.mode=ngx_source::PrivateMode(twinmeleon::ui::display_for(current));
            }
        }
        return ngx_source::lane_count;
    }
    static bool observed=false;
    if(!observed){observed=true;Write("display_panel",",\"hotkey\":118,\"source\":\"ReShade public overlay event\",\"owner\":\"product unified panel\"");}
    ngx_source::DisplaySettings settings;{std::scoped_lock display_lock(ngx_source::display_mutex);settings=ngx_source::display;}
    auto layoutValue=twinmeleon::ui::layout_for(ngx_source::DisplayMode(settings.mode));
    bool changed=false;
    if(normal_startup && !pending_session && ui_enabled!=*enabled)RequestMasterEnabled(*enabled);
    DrawUnifiedPage(runtime,preferences->selected,*widgets,*preferences,settings,layoutValue,changed);
    *enabled=ui_enabled;
    if(changed) {settings.mode=ngx_source::PrivateMode(twinmeleon::ui::display_for(layoutValue));CommitDisplaySettings(settings);}
    preferences->panel_input.modal=plugin_catalog.confirmation.visible||plugin_catalog.settings.visible;
    return ngx_source::lane_count;
}

#include "source_control.inl"

bool twinmeleon::reshade_addon::register_dual_nr(HMODULE module) {
        twmn_diagnostics::Initialize();
        addon_module=module;
        std::vector<wchar_t> path(32768);
        const auto length = GetEnvironmentVariableW(L"TWINMELEON_NGX_PROBE_LOG", path.data(), static_cast<DWORD>(path.size()));
        if(length>=32768) return FALSE;
        normal_startup=length==0;
        if(!normal_startup) {
            log_handle = CreateFileW(path.data(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (log_handle == INVALID_HANDLE_VALUE) return FALSE;
        }
        if(const auto error=twmn_diagnostics::JoinBudget(GetCurrentProcessId()); error) {
            WriteRecord("trace_setup_failed",",\"win32\":"+std::to_string(error)+",\"detailed_trace\":false",true);
            // Normal sessions open observer.jsonl later; preserve this startup
            // failure in ReShade's already available log as well.
            const auto message="Detailed trace budget setup failed win32="+std::to_string(error)+"; detailed tracing disabled";
            reshade::log::message(reshade::log::level::error,message.c_str());
        }
        continuation::report=&Write;
        if(!normal_startup) {
        wchar_t split[2]{}; continuation::enabled=GetEnvironmentVariableW(L"TWINMELEON_NGX_SPLIT",split,2)==1 && split[0]>=L'1' && split[0]<=L'6';
        continuation::route_only=split[0]==L'2';
        continuation::separate_submit=split[0]>=L'3' && split[0]<=L'6';
        ngx_source::enabled=split[0]>=L'4' && split[0]<=L'6'; ngx_source::replace_evaluation=split[0]>=L'5' && split[0]<=L'6';
        {
            wchar_t budget[24]{}; GetEnvironmentVariableW(L"TWINMELEON_NGX_DEADLINE",budget,24); ngx_source::deadline=std::wcstoull(budget,nullptr,10);
            const auto count=GetEnvironmentVariableW(L"TWINMELEON_NGX_BRIDGE_MARKER",nullptr,0); if(count) { std::vector<wchar_t> marker(count); GetEnvironmentVariableW(L"TWINMELEON_NGX_BRIDGE_MARKER",marker.data(),count); ngx_source::ready_file=marker.data(); }
        }
        snapshot_requested=GetEnvironmentVariableW(L"TWINMELEON_NGX_SNAPSHOT",nullptr,0)>1;
        wchar_t manual_flag[2]{}; manual=GetEnvironmentVariableW(L"TWINMELEON_NGX_MANUAL",manual_flag,2)==1 && manual_flag[0]==L'1';
        if(manual) capture_evaluations=ngx_source::target_frames=std::numeric_limits<unsigned>::max();
        // Snapshot timing does not delay algorithm processing. Helpers keep
        // consuming frames until the final screenshot and explicit close.
        if(snapshot_requested) ngx_source::target_frames=std::numeric_limits<unsigned>::max();
        wchar_t lanes[2]{}; if(GetEnvironmentVariableW(L"TWINMELEON_NGX_LANES",lanes,2)==1 && lanes[0]==L'2') ngx_source::lane_count=2;
        wchar_t ui[2]{}; ngx_source::native_ui=GetEnvironmentVariableW(L"TWINMELEON_NGX_NATIVE_UI",ui,2)==1 && ui[0]==L'1';
        ngx_source::open_menus=GetEnvironmentVariableW(L"TWINMELEON_NGX_OPEN_MENUS",ui,2)==1 && ui[0]==L'1';
        if(ngx_source::open_menus) {
            wchar_t keys[32]{}; const auto key_length=GetEnvironmentVariableW(L"TWINMELEON_NGX_MENU_KEYS",keys,32);
            if(!key_length || key_length>=32) throw std::runtime_error("Explicit diagnostic menu keys are missing or exceed Win32 buffer");
            ngx_source::menu_keys=ngx_diagnostic::MenuKeys(input_probe::Utf8(keys));
        }
        ngx_source::exercise_display=GetEnvironmentVariableW(L"TWINMELEON_NGX_EXERCISE_DISPLAY",ui,2)==1 && ui[0]==L'1';
        if(ngx_source::native_ui) ngx_source::experimental_ui_log.open(std::filesystem::path(path.data()).replace_extension(L"ui.txt"),std::ios::binary);
        wchar_t warmup[24]{};
        if(GetEnvironmentVariableW(L"TWINMELEON_NGX_WARMUP_MS",warmup,24)>0) warmup_ms=std::wcstoull(warmup,nullptr,10);
        if(GetEnvironmentVariableW(L"TWINMELEON_NGX_SNAPSHOT_AFTER_MS",warmup,24)>0) snapshot_after_ms=std::wcstoull(warmup,nullptr,10);
        capture_start_tick=GetTickCount64();
        QueryPerformanceFrequency(&qpc_frequency);
        if(!normal_startup) Write("start", ",\"pid\":" + std::to_string(GetCurrentProcessId()) + ",\"capture_evaluations\":" + std::to_string(capture_evaluations)+",\"manual\":"+(manual?"true":"false")+",\"qpc_frequency\":"+std::to_string(qpc_frequency.QuadPart)+",\"warmup_ms\":"+std::to_string(warmup_ms)+",\"snapshot_after_ms\":"+std::to_string(snapshot_after_ms)+",\"capture_start_tick\":"+std::to_string(capture_start_tick)+",\"split_enabled\":"+(continuation::enabled && !continuation::route_only ? "true" : "false")+",\"separate_submit\":"+(continuation::separate_submit?"true":"false")+",\"input_snapshot\":"+(ngx_source::enabled?"true":"false")+",\"host_output\":"+(ngx_source::replace_evaluation?"true":"false")+",\"snapshot_requested\":"+(snapshot_requested ? "true" : "false"));
        }
        continuation::boundary=[](ID3D12CommandQueue* queue,ID3D12Fence* fence,UINT64 value,const continuation::Segment& segment) {
            if(!segment.capture_inputs && segment.inputs[3] && twinmeleon::downstream_replay::diagnostic_output_boundary_enabled()) {
                long long actual=-1;
                for(const auto &item:continuation::States(segment.inputs[3].Get(),ngx_source_consumption::ReadPurpose::diagnostic))
                    if(item.subresource==0 || (item.subresource==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES && actual<0))actual=item.state;
                twinmeleon::downstream_replay::diagnostic_output_boundary(segment.evaluation,segment.inputs[3].Get(),actual);
            }
            try { ngx_source::Boundary(queue,fence,value,segment); }
            catch(const ngx_host::HostFailure& error) {
                if(!normal_startup)throw;
                // Native NGX is already recorded/executed. Discard only the
                // delegated work and still submit the game's continuation.
                HostFailed("NGX source/host boundary",error);
            }
            catch(const std::runtime_error& error) {
                Write("observer_error",",\"operation\":\"NGX source/host boundary\",\"detail\":"+JsonString(error.what()));
                if(ngx_source_validation::Enabled()){Microsoft::WRL::ComPtr<ID3D12Device> device;queue->GetDevice(IID_PPV_ARGS(&device));continuation::ReportDred(device.Get());}
                throw;
            }
        };
        HMODULE pinned = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&ObserveEvaluate), &pinned)) {
            Write("observer_error", ",\"operation\":\"pin observer module\"");
            processing_failed = true;
        }
        ngx_source::game_input.closing=&SourceClosing;
        ngx_resource_audit::Install(&Write);
        ngx_observation_audit::source_report=&Write;
        wchar_t observation_flag[2]{};
        ngx_observation_copy::enabled=GetEnvironmentVariableW(L"TWINMELEON_OBSERVATION_COPY_INPUTS",observation_flag,2)==1 && observation_flag[0]==L'1';
        if(ngx_observation_copy::enabled)Write("observation_copy_experiment",",\"enabled\":true,\"public_copy_only\":true,\"max_buffer_bytes\":128,\"normal_startup_default\":false");
        reshade::register_event<reshade::addon_event::init_device>(InitDevice);
        reshade::register_event<reshade::addon_event::init_pipeline>(ngx_source_shader_usage::Created);
        reshade::register_event<reshade::addon_event::init_pipeline_layout>(ngx_source_root_signature::Created);
        reshade::register_event<reshade::addon_event::init_resource>(InitObservationResource);
        reshade::register_event<reshade::addon_event::destroy_resource>(DestroyResource);
        reshade::register_event<reshade::addon_event::destroy_device>(DestroyObservationDevice);
        reshade::register_event<reshade::addon_event::init_command_list>(InitList);
        reshade::register_event<reshade::addon_event::init_command_queue>(InitSourceQueue);
        reshade::register_event<reshade::addon_event::destroy_command_queue>(DestroySourceQueue);
        reshade::register_event<reshade::addon_event::reset_command_list>(ResetList);
        reshade::register_event<reshade::addon_event::close_command_list>(CloseList);
        reshade::register_event<reshade::addon_event::execute_command_list>(ExecuteList);
        reshade::register_event<reshade::addon_event::destroy_command_list>(DestroyList);
        reshade::register_event<reshade::addon_event::barrier>(Barrier);
        reshade::register_event<reshade::addon_event::init_swapchain>(InitSwapchain);
        reshade::register_event<reshade::addon_event::destroy_swapchain>(DestroySwapchain);
        reshade::register_event<reshade::addon_event::init_effect_runtime>(InitRuntime);
        reshade::register_event<reshade::addon_event::destroy_effect_runtime>(DestroyRuntime);
        reshade::register_event<reshade::addon_event::present>(Present);
        reshade::register_event<reshade::addon_event::finish_present>(FinishPresent);
        reshade::register_event<reshade::addon_event::reshade_begin_effects>(LateScene);
        reshade::register_event<reshade::addon_event::reshade_present>(Screenshot);
        reshade::register_event<reshade::addon_event::reshade_overlay>(DrawPanel);
    return true;
}

void twinmeleon::reshade_addon::unregister_dual_nr() {
        ngx_resource_audit::Uninstall();
        // Pinned diagnostic module: hooks live until process termination. No thread suspension in loader lock.
        Write("stop", ",\"evaluations\":" + std::to_string(evaluations.load()));
        if(log_handle!=INVALID_HANDLE_VALUE) CloseHandle(log_handle); log_handle = INVALID_HANDLE_VALUE;
}
