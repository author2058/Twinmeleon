#include "d3d12_downstream_replay.hpp"
#include "d3d12_root_signature_metadata.hpp"
#include "d3d12_action_hook_state.hpp"
#include "d3d12_action_recorder_internal.hpp"
#include "d3d12_resource_lifetime.hpp"
#include "d3d12_shader_usage.hpp"
#include "d3d12_bound_descriptor_table.hpp"
#include "d3d12_replay_resource_parts.hpp"
#include "d3d12_replay_descriptor_arena.hpp"
#include "d3d12_cpu_table_heap_pool.hpp"
#include "d3d12_replay_retirement.hpp"
#include "d3d12_pixel_capture_settings.hpp"
#include "d3d12_replay_immediate_writes.hpp"
#include "d3d12_command_context_identity.hpp"
#include "d3d12_replay_table_updates.hpp"
#include "d3d12_replay_mutex.hpp"
#include "d3d12_replay_branch_demand.hpp"
#include "d3d12_descriptor_versions.hpp"
#include "d3d12_descriptor_addresses.hpp"
#include "d3d12_descriptor_mirrors.hpp"
#include "d3d12_enhanced_layouts.hpp"
#include <shared_mutex>
#include <d3d12sdklayers.h>
#include "../../../tools/dual-nr/ngx-probe/native_descriptor_heaps.hpp"
#include "../../../tools/dual-nr/ngx-probe/pixel_pair_diagnostic.hpp"
#include <map>
#include <optional>
#include <set>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <mutex>
#include <deque>
#include <unordered_map>
#include <tuple>
#include "../diagnostics/logging.hpp"
#include "../diagnostics/dual_nr_cost_probe.hpp"

namespace twinmeleon::downstream_replay {
std::string diagnostic_stack(void *const *,USHORT);
namespace {
using Microsoft::WRL::ComPtr;
using ngx_host::Check;
using ngx_host::Transition;
using ngx_pixels::Readback;
thread_local bool busy = false;
std::atomic<bool> publish_enabled = false;
struct State;
std::atomic<State*> initialized_state{};
void configure_operation_statistics() {
    namespace stats=operation_trace::statistics;
    stats::configure(publishing() && logging::Enabled(logging::Level::debug),[](const stats::period& value) {
        logging::Write(logging::Level::debug,stats::json(value));
    });
}
using ResourceLifetime = d3d12_resource_lifetime::state;
#include "d3d12_downstream_view.inl"
#include "d3d12_downstream_descriptor_store.inl"
#include "d3d12_downstream_image.inl"
struct TableBacking {
    UINT64 id=0;
    std::shared_ptr<cpu_table_heaps::Pool::Lease> original_lease;
    ComPtr<ID3D12DescriptorHeap> original;
    d3d12_replay_table_updates::Values<std::shared_ptr<View>> views;
    std::unordered_map<ID3D12Resource*,std::set<UINT>> resources;
    std::set<UINT> valid;
    std::vector<std::pair<UINT,UINT>> ranges;
    bool ranges_dirty=false;
};
struct Table {
    UINT parameter = 0, offset = 0;
    d3d12_replay_table_updates::Values<std::shared_ptr<View>> views;
    d3d12_replay_table_updates::Values<bool> declared, uavs;
    std::shared_ptr<TableBacking> backing;
    std::string missing_shader_srv;
};
struct CachedTable : std::enable_shared_from_this<CachedTable> {
    DescriptorStore::Versions::Watch watch;
    std::vector<std::pair<UINT,std::shared_ptr<View>>> pending;
    std::unordered_map<ID3D12Resource*,std::set<UINT>> resources;
    UINT64 last_serial=0;
    UINT64 gpu=0;bool compute=false;
    Table table;
    std::shared_ptr<d3d12_replay_table_updates::Changes> changes;
    d3d12_root_signature_layout layout;
    ComPtr<d3d12_shader_usage::Usage> program;
    ComPtr<ID3D12RootSignature> root;
    std::map<UINT,std::string> missing;
};
struct PreparedTables {
    std::vector<Table> tables;
    std::vector<std::shared_ptr<CachedTable>> entries;
    std::vector<UINT64> key;
    bool valid=false;
};
struct Context {
    ID3D12GraphicsCommandList* recording_identity=nullptr;
    ComPtr<d3d12_shader_usage::Usage> program;
    ID3D12PipelineState* program_source=nullptr;
    ID3D12RootSignature *root = nullptr,*compute_root = nullptr;
    std::map<UINT,D3D12_GPU_DESCRIPTOR_HANDLE> graphics_tables,compute_tables;
    std::vector<ID3D12DescriptorHeap*> heaps,native_heaps;
    std::vector<D3D12_CPU_DESCRIPTOR_HANDLE> targets;
    D3D12_CPU_DESCRIPTOR_HANDLE depth{};
    std::array<bool,2> draw{};
    PreparedTables graphics_prepared,compute_prepared;
};
struct PrivateDescriptorBinding {
    UINT table=0,slot=0;
    ID3D12Resource *resource=nullptr,*counter=nullptr;
    bool operator==(const PrivateDescriptorBinding&)const=default;
};
struct PrivateDescriptors {
    ComPtr<ID3D12DescriptorHeap> heap;
    UINT offset=0;UINT64 frame=0;
    std::vector<const void*> versions;
    std::vector<PrivateDescriptorBinding> bindings;
    std::vector<Table> snapshots;
};
struct BindingSet {
    UINT64 last_serial=0;
    std::array<PrivateDescriptors,2> sides;
};
struct Drawing {
    ComPtr<ID3D12DescriptorHeap> shader, render, depth;
    bool original_bindings=false;
    UINT shader_offset=0,render_offset=0,depth_offset=0;
    std::vector<Table> tables;
    std::vector<D3D12_CPU_DESCRIPTOR_HANDLE> targets;
    D3D12_CPU_DESCRIPTOR_HANDLE dsv{};
};
struct Work {
    std::map<ID3D12Resource *, Image> images;
    std::vector<Drawing> drawings;
    UINT draws = 0, dispatches = 0, indirects = 0, copies = 0, clears = 0;
    int host_lane = -1;
};
struct State {
    std::filesystem::path directory;
    ULONGLONG started = GetTickCount64(), after = 35000;
    replay_mutex mutex;
    DescriptorStore descriptors;
    std::unordered_map<ID3D12Resource*,std::unordered_map<CachedTable*,std::weak_ptr<CachedTable>>> resource_tables;
    using TableKey=std::tuple<SIZE_T,std::uintptr_t,std::uintptr_t,UINT,UINT,UINT>;
    std::map<TableKey,std::shared_ptr<CachedTable>> table_cache;
    std::map<std::tuple<SIZE_T,UINT,UINT>,std::weak_ptr<TableBacking>> table_backings;
    std::shared_ptr<cpu_table_heaps::Pool> cpu_table_heaps;
    std::map<std::vector<UINT64>,BindingSet> binding_cache;
    std::vector<PrivateDescriptorBinding> descriptor_binding_scratch;
    std::vector<UINT> descriptor_slot_scratch;
    UINT64 next_table_backing_id=0;
    bool new_table_cache_entries=false;
    UINT64 table_slots_resolved=0,table_cache_hits=0,private_descriptor_reuses=0,private_descriptor_versions=0;
    std::map<ID3D12GraphicsCommandList *, Context> contexts;
    std::map<ID3D12Resource *, D3D12_RESOURCE_STATES> states;
    d3d12_enhanced_layouts::Tracker enhanced_layouts;
    UINT64 enhanced_copy_bridges=0;
    std::map<ID3D12Resource *,std::map<UINT,D3D12_RESOURCE_STATES>> substates;
    struct StateObservation {
        ID3D12GraphicsCommandList *list = nullptr;
        DWORD thread = 0;
        UINT subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        D3D12_RESOURCE_STATES before = D3D12_RESOURCE_STATE_COMMON, after = D3D12_RESOURCE_STATE_COMMON;
        UINT64 sequence = 0;
        const char *origin = "created";
    };
    std::map<ID3D12Resource *, StateObservation> state_observations;
    struct DiagnosticState { StateObservation state; ID3D12GraphicsCommandList *native_list; unsigned side; };
    std::map<ID3D12Resource *,std::vector<DiagnosticState>> diagnostic_states;
    struct MissedObservation { StateObservation state; std::array<void *,8> stack{}; USHORT count = 0; };
    std::map<ID3D12Resource *, MissedObservation> nested_observations;
    UINT64 state_observation_sequence = 0;
    std::array<Work,2> branches;
    branch_demand demand;
    ComPtr<ID3D12Resource> native_scene;
    struct Retired {
        UINT64 serial = 0;
        std::vector<Drawing> drawings;
        std::vector<ComPtr<ID3D12Resource>> images;
    };
    std::deque<Retired> retired;
    std::vector<Drawing> drawing_pool;
    ComPtr<ID3D12Fence> finished;
    ComPtr<ID3D12Fence> presentation_handoff;
    UINT64 presentation_handoff_value=0;
    bool presentation_transition=false;
    final_frame published;
    UINT64 epoch = 0, serial = 0;
    UINT64 private_allocations = 0, descriptor_allocations = 0;
    UINT64 scene_sources = 0;
    bool captured = false, manual_capture = false;
    pixel_capture_receipt capture_receipt;
    bool wait_capture_ready = false, capture_ready_seen = false;
    UINT64 capture_target = 1, capture_count = 0;
    struct StagePixels {UINT64 source;const char* operation;uintptr_t resource;D3D12_RESOURCE_DESC shape;ComPtr<ID3D12Resource> reference;Readback original,shadow;};
    bool capture_stages = false;
    std::vector<StagePixels> stage_pixels;
    std::array<UINT64,2> unequal_capture_frames{};
    std::array<double,2> capture_maximum{};
    bool validation = false;
    bool reported_heap_catalog_disagreement = false;
    bool reported_shader_table_extent = false;
    bool reported_first_private_dispatch = false;
    bool reported_bound_heap_alias = false;
    std::atomic<bool> reported_missing_copy_source{false};
    bool reported_validation_list = false;
    bool reported_multimip_copy = false;
    bool reported_upstream_dependency = false;
    uintptr_t seed_recording=0;
    std::set<ID3D12Resource *> reported_uav_reads;
    ULONGLONG last_progress = 0;
    bool extra_evaluation_reported = false, indirect_reported = false,readback_sink_reported=false,submitted_import_reported=false;
    UINT64 game_presents=0,runtime_presents=0,native_presents=0,finish_calls=0,seed_game_presents=0;
    unsigned branch = 0;
    Work &work() { return branches[branch]; }
    std::set<ID3D12CommandList *> lists, source_lists;
    std::set<ID3D12CommandList *> unmirrored_barrier_lists;
    struct PendingBarrier {D3D12_RESOURCE_BARRIER value{};std::array<void *,8> stack{};USHORT frames=0;UINT64 sequence=0;};
    std::map<ID3D12GraphicsCommandList *,std::vector<PendingBarrier>> pending_private_barriers;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    std::set<DWORD> threads;
    unsigned long long source = 0;
    ID3D12Resource *seed = nullptr;
    struct SeedPoint {ComPtr<ID3D12Resource> original;D3D12_RESOURCE_STATES state=D3D12_RESOURCE_STATE_COMMON;std::array<ComPtr<ID3D12Resource>,2> images;bool entry_known=false, initialized=false,independent=false;};
    std::map<unsigned long long,SeedPoint> seed_points;
    std::set<unsigned long long> executed_sources;
    struct NativeBorrow {ComPtr<ID3D12Resource> resource;UINT part;D3D12_RESOURCE_STATES before,after;};
    std::vector<NativeBorrow> native_borrows;
    std::map<std::pair<ID3D12Resource*,UINT>,size_t> native_borrow_indices;
    d3d12_replay_descriptors::Arena descriptor_arena;
    ID3D12Resource *failed_resource = nullptr;
    bool failure_submission_recorded = false, failed_boundary_reported = false;
    D3D12_RESOURCE_STATES seed_state = D3D12_RESOURCE_STATE_COMMON;
    long long seed_registry=-1,seed_catalog=-1;
    std::atomic<bool> done{false};
    bool active = false;
    compatibility_record compatibility;
    std::string failure;
    const char *operation = "metadata";
    void release_manual_capture() {
        if(!manual_capture)return;
        capture_receipt.completed=capture_count;capture_receipt.active=false;capture_receipt.finished=captured;
        if(!captured)capture_receipt.error=failure.empty()?"Pixel capture was interrupted before all samples were written":failure;
        manual_capture=false;directory.clear();
        if(!validation){state_observations.clear();nested_observations.clear();}
    }
    void event(const std::string &fields, bool essential = false) {
        if (directory.empty() || (!essential && (captured || (wait_capture_ready && !capture_ready_seen) || GetTickCount64() - started < after))) return;
        std::ofstream file(directory / "boundary.jsonl", std::ios::binary | std::ios::app);
        file.exceptions(std::ios::failbit | std::ios::badbit);
        file << '{' << fields << "}\n";
    }
    State() {
        wchar_t validation_flag[2]{};
        validation=GetEnvironmentVariableW(L"TWINMELEON_D3D12_VALIDATION",validation_flag,2)==1 && validation_flag[0]==L'1';
        capture_stages=GetEnvironmentVariableW(L"TWINMELEON_DOWNSTREAM_STAGE_PIXELS",validation_flag,2)==1 && validation_flag[0]==L'1';
        wait_capture_ready=GetEnvironmentVariableW(L"TWINMELEON_DOWNSTREAM_REPLAY_WAIT_READY",validation_flag,2)==1 && validation_flag[0]==L'1';
        wchar_t path[32768]{};
        auto length = GetEnvironmentVariableW(L"TWINMELEON_DOWNSTREAM_REPLAY", path, 32768);
        if (length >= 32768) throw std::runtime_error("Downstream replay directory is invalid");
        if (length) directory = path;
        wchar_t value[32]{};
        length = GetEnvironmentVariableW(L"TWINMELEON_DOWNSTREAM_REPLAY_AFTER_MS", value, 32);
        if (length) {
            size_t end = 0;
            after = std::stoull(value, &end);
            if (end != length) throw std::runtime_error("Downstream replay capture time is invalid");
        }
        length = GetEnvironmentVariableW(L"TWINMELEON_DOWNSTREAM_REPLAY_FRAMES", value, 32);
        if(length) {
            size_t end = 0;
            capture_target = std::stoull(value, &end);
            if(end != length || !capture_target)throw std::runtime_error("Downstream replay capture count is invalid");
        }
        initialized_state.store(this,std::memory_order_release);
    }
    ~State(){initialized_state.store(nullptr,std::memory_order_release);}
    void skip(const std::string &message) {
        operation_trace::unsupported(message);
        if(compatibility.skip(operation_trace::numbered(message))) {
            logging::Write(logging::Level::warn,"Downstream replay skipped unsupported operation: "+message+"; partial output continues and may differ.");
            event("\"event\":\"unsupported_skipped\",\"source\":"+std::to_string(source)+",\"operation\":"+ [&]{std::ostringstream quoted;quoted<<std::quoted(message);return quoted.str();}(),true);
        }
    }
    #include "d3d12_downstream_failure.inl"
};
State &state() { static State value; return value; }
template<class Action> void invoke(Action action,bool descriptor_lifetime=false) noexcept {
    if ((!enabled() && !(descriptor_lifetime && retain_cpu_metadata.load(std::memory_order_relaxed))) || busy) return;
    ngx_cost::Scope idle_cost(ngx_cost::postfx_idle_metadata,descriptor_lifetime && !enabled());
    // Sample the common metadata/locking path without timing every API call.
    static thread_local unsigned sample = 0;
    const bool measured = ngx_cost::Enabled() && (++sample & 63U) == 0;
    ngx_cost::Scope total_cost(ngx_cost::replay_route_sample64, measured);
    busy = true;
    struct Exit { ~Exit() { busy = false; } } exit;
    try {
        auto &s = state();
        ngx_cost::Scope lock_cost(ngx_cost::replay_lock_sample64, measured);
        std::scoped_lock lock(s.mutex);
        lock_cost.Stop();
        scoped_device_observation_suppression suppressed;
        action(s);
    } catch (const unsupported_operation &error) {
        auto& s=state();std::scoped_lock lock(s.mutex);s.skip(error.what());
    } catch (const std::runtime_error &error) {
        auto& s=state();std::scoped_lock lock(s.mutex);s.fail(error.what());
    } catch (const std::bad_alloc &error) {
        auto& s=state();std::scoped_lock lock(s.mutex);s.fail(error.what());
    }
}
template<class Action> void invoke_branches(Action action) noexcept {
    invoke([&](State &s) {
        for (s.branch = 0; s.branch < s.branches.size(); ++s.branch) {
            if(!(s.demand.mask&(1u<<s.branch)))continue;
            try { action(s); }
            catch(const unsupported_operation& error) { s.skip(error.what()); }
        }
        s.branch = 0;
    });
}
bool first_branch(const State& s) { return s.demand.first(s.branch); }
bool last_branch(const State& s) { return s.demand.last(s.branch); }
template<class T> ComPtr<T> native(T *value) {
    ComPtr<T> result;
    if (!value) return result;
    const auto status = value->QueryInterface(continuation::unwrapped_object,
        reinterpret_cast<void **>(result.GetAddressOf()));
    if (status == E_NOINTERFACE) result = value;
    else Check(status, "Downstream unwrap");
    return result;
}
Context& context(State& s,ID3D12GraphicsCommandList* list) {
    return d3d12_command_context_identity::remember(s.contexts,list,
        [](auto* live){return native(live).Get();});
}
void remember_state(State &s,ID3D12Resource *resource,ID3D12GraphicsCommandList *list,UINT part,
    D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after,const char *origin) {
    if(!s.validation)return;
    auto &history=s.diagnostic_states[resource];
    if(history.size()==32)history.erase(history.begin());
    history.push_back({{list,GetCurrentThreadId(),part,before,after,++s.state_observation_sequence,origin},native(list).Get(),s.branch});
}
std::string state_evidence(State &s, ID3D12Resource *resource) {
    std::string fields = ",\"resource\":" + std::to_string(reinterpret_cast<uintptr_t>(resource));
    const auto base=s.states.find(resource);
    fields += ",\"base_state\":" + (base==s.states.end()?std::string("null"):std::to_string(base->second));
    const auto parts=s.substates.find(resource);
    fields += ",\"part0_state\":" + (parts==s.substates.end() || !parts->second.contains(0)?std::string("null"):std::to_string(parts->second.at(0)));
    if(const auto found=s.state_observations.find(resource);found!=s.state_observations.end()) {
        const auto &o=found->second;
        fields += ",\"last_origin\":\"" + std::string(o.origin) + "\",\"last_sequence\":" + std::to_string(o.sequence) +
            ",\"last_list\":" + std::to_string(reinterpret_cast<uintptr_t>(o.list)) + ",\"last_thread\":" + std::to_string(o.thread) +
            ",\"last_part\":" + std::to_string(o.subresource) + ",\"last_before\":" + std::to_string(o.before) + ",\"last_after\":" + std::to_string(o.after);
    }
    if(const auto found=s.nested_observations.find(resource);found!=s.nested_observations.end()) {
        const auto &o=found->second.state;
        fields += ",\"nested_sequence\":" + std::to_string(o.sequence) + ",\"nested_list\":" + std::to_string(reinterpret_cast<uintptr_t>(o.list)) +
            ",\"nested_before\":" + std::to_string(o.before) + ",\"nested_after\":" + std::to_string(o.after) + ",\"nested_part\":" + std::to_string(o.subresource) + ",\"nested_stack\":[";
        for(USHORT i=0;i<found->second.count;++i) {
            if(i)fields+=',';
            HMODULE module=nullptr;
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(found->second.stack[i]),&module);
            fields+=std::to_string(reinterpret_cast<uintptr_t>(found->second.stack[i])-reinterpret_cast<uintptr_t>(module));
        }
        fields+=']';
    }
    return fields;
}
void change(ID3D12GraphicsCommandList *list, ID3D12Resource *resource,
    D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    if (before == after) return;
    auto barrier = ngx_pixels::Change(resource, before, after);
    list->ResourceBarrier(1, &barrier);
}
bool running(const State &s) { return s.active && !s.done && s.failure.empty() && native_evaluation_depth==0 && !native_only_render_pass; }
void touch(State &s, ID3D12GraphicsCommandList *list) {
    s.lists.insert(list);
    s.lists.insert(native(list).Get());
    s.source_lists.insert(list);s.source_lists.insert(native(list).Get());
    s.threads.insert(GetCurrentThreadId());
    if (s.threads.size() != 1 && !command_replay_depth) throw std::runtime_error("Downstream replay recording is concurrent; execution-order mapping is required");
}
View lookup(State &s, D3D12_CPU_DESCRIPTOR_HANDLE handle, bool resource_only=false) {
    auto value=s.descriptors.get(handle.ptr);
    if(!value) {
        logging::Checkpoint(logging::Level::error,"{\"event\":\"g3_missing_target_descriptor\",\"handle\":"+std::to_string(handle.ptr)+
            ",\"source\":"+std::to_string(s.source)+",\"branch\":"+std::to_string(s.branch)+
            ",\"operation\":\""+s.operation+"\",\"observed_views\":"+std::to_string(s.descriptors.versions.size())+"}");
        throw std::runtime_error("Downstream descriptor creation/copy was not observed handle="+std::to_string(handle.ptr));
    }
    if(value->retired())throw std::runtime_error("Downstream target descriptor refers to a retired resource");
    if(!resource_only && !value->description_known)
        throw std::runtime_error("Downstream dependent target requires an unobserved native view description; kind="+
            std::to_string(value->kind)+" handle="+std::to_string(handle.ptr));
    return *value;
}
ID3D12Resource *mapped_read(State &s, ID3D12Resource *resource) {
    auto found = s.work().images.find(resource);
    return found != s.work().images.end() && found->second.epoch == s.epoch ? found->second.read() : resource;
}
ID3D12Resource *mapped_write(State &s,ID3D12Resource* resource) {
    const auto found=s.work().images.find(resource);
    return found!=s.work().images.end() && found->second.epoch==s.epoch?found->second.writable():resource;
}
bool owns(State &s, ID3D12Resource *resource) { return mapped_read(s,resource) != resource; }
#include "d3d12_downstream_replay_borrow.inl"
#include "d3d12_downstream_replay_images.inl"
#include "d3d12_downstream_replay_stage_pixels.inl"
#include "d3d12_downstream_replay_descriptors.inl"
void create(State &s, const View &view, D3D12_CPU_DESCRIPTOR_HANDLE to, D3D12_CPU_DESCRIPTOR_HANDLE native_to = {}) {
    ngx_cost::Scope cost(ngx_cost::replay_create);
    auto *resource = view.retired()?view.resource:view.kind>=3?mapped_write(s,view.resource):mapped_read(s,view.resource);
    if (view.descriptor && (view.retired() || (resource == view.resource && mapped_read(s, view.counter) == view.counter))) {
        if (!native_to.ptr) throw std::runtime_error("Private shader view has no native destination identity");
        native(s.device.Get())->CopyDescriptorsSimple(1,native_to,view.descriptor->cpu(),D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        return;
    }
    switch (view.kind) {
    case 1: s.device->CreateConstantBufferView(&view.cbv, to); break;
    case 2: s.device->CreateShaderResourceView(resource, view.implicit ? nullptr : &view.srv, to); break;
    case 3: s.device->CreateUnorderedAccessView(resource, mapped_write(s, view.counter), view.implicit ? nullptr : &view.uav, to); break;
    case 4: s.device->CreateRenderTargetView(resource, view.implicit ? nullptr : &view.rtv, to); break;
    case 5: s.device->CreateDepthStencilView(resource, view.implicit ? nullptr : &view.dsv, to); break;
    default: throw std::runtime_error("Downstream descriptor kind is unsupported");
    }
}
// Only consumers materialize shader-view records from the disabled period.
// Producers publish immutable metadata and never inspect this lazy snapshot.
void materialize_shader_descriptor(State& s,ID3D12Device* device,View& value) {
    if(value.descriptor || !value.kind || value.kind>3 || value.retired())return;
    auto actual=native(device);
    auto slot=s.descriptors.pool(actual.Get())->allocate(actual.Get(),[](HRESULT result,const char* text){Check(result,text);});
    if(value.kind==1)actual->CreateConstantBufferView(&value.cbv,slot->cpu());
    if(value.kind==2)actual->CreateShaderResourceView(value.resource,value.implicit?nullptr:&value.srv,slot->cpu());
    if(value.kind==3)actual->CreateUnorderedAccessView(value.resource,value.counter,value.implicit?nullptr:&value.uav,slot->cpu());
    value.descriptor=std::move(slot);
}
#include "d3d12_downstream_replay_root_diagnostic.inl"
#include "d3d12_downstream_replay_tables.inl"
#include "d3d12_downstream_replay_bindings.inl"
#include "d3d12_downstream_replay_dependency_evidence.inl"
void restore(ID3D12GraphicsCommandList *list, const Context &c) {
    list->SetDescriptorHeaps(static_cast<UINT>(c.heaps.size()), c.heaps.data());
    for (auto [parameter, value] : c.graphics_tables) list->SetGraphicsRootDescriptorTable(parameter, value);
    for (auto [parameter, value] : c.compute_tables) list->SetComputeRootDescriptorTable(parameter, value);
    list->OMSetRenderTargets(static_cast<UINT>(c.targets.size()), c.targets.data(), FALSE,
        c.depth.ptr ? &c.depth : nullptr);
}
}
bool enabled() noexcept {
    static const bool value = GetEnvironmentVariableW(L"TWINMELEON_DOWNSTREAM_REPLAY", nullptr, 0) != 0;
    if (value || publish_enabled.load(std::memory_order_relaxed)) {
        deferred_commands_enabled.store(true,std::memory_order_release);
        dependency_diagnostic.store(diagnostic_dependency,std::memory_order_release);
        address_dependency.store(dependent_address,std::memory_order_release);
        static const auto stage_hook=[]()->decltype(&diagnostic_after_original){wchar_t flag[2]{};return GetEnvironmentVariableW(L"TWINMELEON_DOWNSTREAM_STAGE_PIXELS",flag,2)==1 && flag[0]==L'1'?diagnostic_after_original:nullptr;}();
        static const route_callbacks callbacks{alias, reset, heaps, root, table, compute_root, compute_table,
            targets, barriers, before_draw, after_draw, clear_target, clear_depth, before_copy, copy_texture, copy_resource, unsupported, dispatch, after_dispatch, before_indirect, after_indirect,pipeline,seed_pending,resolve_seed,copy_buffer,activate_source,execution_active,begin_commands,end_commands,submitted,copy_views,dependent_resource,ray_dispatch,recording_failure,write_immediate,clear_float,stage_hook,observe_enhanced_barriers};
        route_observer.store(&callbacks, std::memory_order_relaxed);
    }
    return value || publish_enabled.load(std::memory_order_relaxed);
}
void configure(bool value) noexcept {
    // Disabling replay must not start a different observer for a hypothetical
    // future consumer. A pipeline consumer that already claimed its catalog
    // continues independently; a later selection starts observation on demand.
    const bool stopping = !value && publish_enabled.load(std::memory_order_relaxed);
    publish_enabled.store(value,std::memory_order_relaxed);deferred_commands_enabled.store(value,std::memory_order_release);
    configure_operation_statistics();enabled();
    if(stopping) {
        const auto* recorder=active_recorder.load(std::memory_order_acquire);
        logging::Checkpoint(logging::Level::info,std::string("{\"event\":\"postfx_observation_stopped\",\"legacy_content_observer_active\":")+
            (recorder && recorder->needs_descriptor_observation()?"true":"false")+"}");
    }
}
bool publishing() noexcept { return publish_enabled.load(std::memory_order_relaxed); }
#include "d3d12_downstream_runtime_retry.inl"
bool handoff_descriptor_contents(DescriptorContentReceiver receiver,void* context,std::atomic_bool& ready) noexcept {
    if(!enabled())return false;
    auto& store=state().descriptors;
    std::unique_lock pause(store.gate);
    if(ready.load(std::memory_order_acquire))return true;
    const auto started=GetTickCount64();std::size_t entries=0;
    store.aliases.visit([&](const auto& aliases) {
    store.versions.visit([&](SIZE_T address,const std::shared_ptr<View>& value) {
        if(!value || value->retired())return;
        ++entries;
        receiver(context,address,value->kind,value->resource,value->content_signature);
        for(const auto& [key,alias]:aliases)
            if(alias.native_start!=alias.public_start && address>=alias.native_start && address-alias.native_start<alias.span)
                receiver(context,alias.public_start+(address-alias.native_start),value->kind,value->resource,value->content_signature);
    });
    });
    ready.store(true,std::memory_order_release);
    logging::Checkpoint(logging::Level::info,"{\"event\":\"descriptor_content_handoff\",\"entries\":"+
        std::to_string(entries)+",\"elapsed_ms\":"+std::to_string(GetTickCount64()-started)+"}");
    return true;
}
#include "d3d12_downstream_replay_capture_control.inl"
compatibility_status read_compatibility() noexcept {
    if(!enabled())return {};
    auto& s=state();std::scoped_lock lock(s.mutex);return s.compatibility.snapshot();
}
void diagnostic_present_boundary(bool runtime) noexcept {
    invoke([&](State &s){if(!s.directory.empty()){if(runtime)++s.runtime_presents;else ++s.game_presents;}});
}
bool diagnostic_output_boundary_enabled() noexcept {
    bool result=false;
    // Only the diagnostic enablement is sampled early. Keep the failure and
    // frame predicates in diagnostic_output_boundary at its existing point.
    invoke([&](State &s){result=!s.directory.empty();});
    return result;
}
void diagnostic_output_boundary(unsigned long long source,ID3D12Resource *resource,long long actual_state) noexcept {
    invoke([&](State &s) {
        const auto found=s.seed_points.find(source);
        if(source!=s.source || found==s.seed_points.end() || s.failure.empty() || s.failed_boundary_reported || s.directory.empty())return;
        s.event("\"event\":\"failed_seed_actual_boundary\",\"source\":"+std::to_string(source)+
            ",\"recorded_entry\":"+std::to_string(found->second.state)+",\"submitted_entry\":"+std::to_string(actual_state)+
            ",\"seed_original\":"+std::to_string(reinterpret_cast<uintptr_t>(found->second.original.Get()))+
            ",\"boundary_original\":"+std::to_string(reinterpret_cast<uintptr_t>(native(resource).Get())),true);
        s.failed_boundary_reported=true;
    });
}
bool latest(final_frame &frame,output_health* health) noexcept {
    bool available = false;
    invoke([&](State &s) {
        if(health){health->failed=!s.failure.empty();health->error=s.failure;}
        if (s.failure.empty() && s.published.serial) { frame=s.published; available=true; }
    });
    return available;
}
#include "d3d12_downstream_swapchain.inl"
void created(ID3D12Resource* resource,D3D12_RESOURCE_STATES initial) noexcept {
    invoke([&](State& s){const auto key=native(resource).Get();s.states[key]=initial;s.substates.erase(key);s.enhanced_layouts.forget(key);
        if(!s.directory.empty())s.state_observations[key]={nullptr,GetCurrentThreadId(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,initial,initial,++s.state_observation_sequence,"created"};});
}
void retire_device(ID3D12Device* device) noexcept {
    invoke([&](State& s) {
        const auto actual=native(device);
        if(s.device && native(s.device.Get()).Get()!=actual.Get())return;
        if(s.manual_capture){logging::Write(logging::Level::warn,"Pixel capture interrupted: the graphics device was closed.");s.release_manual_capture();}
        if(!s.directory.empty() && s.epoch) {
            std::ofstream file(s.directory/"lifetime.json",std::ios::binary);
            file << "{\"completed_frames\":" << s.serial << ",\"private_allocations\":" << s.private_allocations
                 << ",\"descriptor_allocations\":" << s.descriptor_allocations << ",\"observed_views\":" << s.descriptors.versions.size()
                 << ",\"retained_frames\":" << s.retired.size() << ",\"free_drawings\":" << s.drawing_pool.size() << "}\n";
        }
        s.active=false;s.published={};s.branches={};s.native_scene.Reset();s.demand.mask=3;s.retired.clear();s.drawing_pool.clear();s.seed_points.clear();s.executed_sources.clear();clear_native_borrows(s);s.descriptor_arena.Clear();
        s.contexts.clear();s.table_cache.clear();s.table_backings.clear();s.cpu_table_heaps.reset();s.binding_cache.clear();s.resource_tables.clear();s.descriptors.clear();s.states.clear();s.substates.clear();s.enhanced_layouts.clear();
        s.state_observations.clear();s.state_observation_sequence=0;
        s.nested_observations.clear();
        s.diagnostic_states.clear();s.reported_upstream_dependency=false;
        s.queue.Reset();s.device.Reset();s.finished.Reset();s.presentation_handoff.Reset();s.presentation_handoff_value=0;s.presentation_transition=false;
        s.lists.clear();s.source_lists.clear();s.threads.clear();
        s.done=false;s.failure.clear();s.captured=false;s.capture_count=0;s.unequal_capture_frames={};s.capture_maximum={};s.seed=nullptr;s.serial=s.epoch=s.private_allocations=s.descriptor_allocations=0;
        s.failed_resource=nullptr;s.failure_submission_recorded=false;
        failure_context::stopped.store(false,std::memory_order_release);
    },true);
}
#include "d3d12_downstream_descriptor_producers.inl"
void reset(ID3D12GraphicsCommandList *list) noexcept {
    invoke([&](State &s) { if (!s.done) {
        const auto actual=native(list);
        s.contexts.erase(list);s.contexts.erase(actual.Get());s.source_lists.erase(list);s.source_lists.erase(actual.Get());
        s.pending_private_barriers.erase(actual.Get());s.unmirrored_barrier_lists.erase(actual.Get());
    } });
}
void pipeline(ID3D12GraphicsCommandList *list,ID3D12PipelineState *value) noexcept {
    invoke([&](State& s){if(!s.done){auto& c=context(s,list);auto program=d3d12_shader_usage::Get(value);
        if(c.program.Get()!=program.Get()){c.graphics_prepared.valid=false;c.compute_prepared.valid=false;}
        c.program_source=value;c.program=std::move(program);}});
}
void alias(ID3D12GraphicsCommandList *from, ID3D12GraphicsCommandList *to) noexcept {
    invoke([&](State &s) {
        if (s.done) return;
        const auto found=d3d12_command_context_identity::find(s.contexts,from,
            [](auto* live){return native(live).Get();});
        if (found == s.contexts.end()) return;
        auto copy = found->second;
        copy.recording_identity=native(to).Get();
        for (auto *&heap : copy.heaps) heap = native(heap).Get();
        for(auto& target:copy.targets)target.ptr=s.descriptors.canonical(target.ptr);
        copy.depth.ptr=s.descriptors.canonical(copy.depth.ptr);
        for(auto* tables:{&copy.graphics_tables,&copy.compute_tables})for(auto& [parameter,value]:*tables)
            value.ptr=s.descriptors.native_gpu(value.ptr);
        s.contexts[to] = std::move(copy);
    });
}
void descriptor_heap(ID3D12DescriptorHeap *heap) noexcept {
    invoke([&](State &s) {
        if (s.done || !heap) return;
        auto actual = native(heap);
        const auto public_start = heap->GetCPUDescriptorHandleForHeapStart().ptr;
        const auto native_start = actual->GetCPUDescriptorHandleForHeapStart().ptr;
        const auto description = heap->GetDesc();
        ComPtr<ID3D12Device> device; Check(actual->GetDevice(IID_PPV_ARGS(&device)), "Downstream heap alias device");
        const auto span = SIZE_T(description.NumDescriptors) * device->GetDescriptorHandleIncrementSize(description.Type);
        {std::unique_lock pause(s.descriptors.gate);s.descriptors.versions.clear_range(native_start,span);}
        if (public_start == native_start) return;
        const bool shader = (description.Flags & D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE) != 0;
        s.descriptors.alias({public_start, native_start, span,
            shader ? heap->GetGPUDescriptorHandleForHeapStart().ptr : 0,
            shader ? actual->GetGPUDescriptorHandleForHeapStart().ptr : 0});
    },true);
}
void heaps(ID3D12GraphicsCommandList *list, UINT count, ID3D12DescriptorHeap *const *values) noexcept {
    invoke([&](State &s) {
        if (s.done) return;
        if (auto *recorder = active_recorder.load()) recorder->observe_descriptor_heaps_bound(count, values);
        auto &c = context(s,list);
        std::vector<ID3D12DescriptorHeap *> current;
        c.native_heaps.clear();
        for(UINT i=0;i<count;++i) {
            const auto actual=native(values[i]);current.push_back(values[i]);c.native_heaps.push_back(actual.Get());
            const auto public_cpu=values[i]->GetCPUDescriptorHandleForHeapStart().ptr;
            const auto native_cpu=actual->GetCPUDescriptorHandleForHeapStart().ptr;
            if(public_cpu==native_cpu)continue;
            const auto description=actual->GetDesc();ComPtr<ID3D12Device> device;
            Check(actual->GetDevice(IID_PPV_ARGS(&device)),"Bound heap alias device");
            const auto span=SIZE_T(description.NumDescriptors)*device->GetDescriptorHandleIncrementSize(description.Type);
            const bool shader=(description.Flags&D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE)!=0;
            s.descriptors.alias({public_cpu,native_cpu,span,shader?values[i]->GetGPUDescriptorHandleForHeapStart().ptr:0,shader?actual->GetGPUDescriptorHandleForHeapStart().ptr:0});
            if(s.validation && !s.reported_bound_heap_alias) {
                logging::Checkpoint(logging::Level::info,"{\"event\":\"g3_bound_heap_alias\",\"public_cpu\":"+std::to_string(public_cpu)+
                    ",\"native_cpu\":"+std::to_string(native_cpu)+",\"span\":"+std::to_string(span)+"}");s.reported_bound_heap_alias=true;
            }
        }
        if (c.heaps != current) { c.graphics_tables.clear(); c.compute_tables.clear();c.graphics_prepared.valid=false;c.compute_prepared.valid=false; }
        c.heaps = current;
    });
}
void root(ID3D12GraphicsCommandList *list, ID3D12RootSignature *value) noexcept {
    invoke([&](State &s) { if (!s.done) { auto &c = context(s,list); if (c.root != value) {c.graphics_tables.clear();c.graphics_prepared.valid=false;} c.root = value; } });
}
void table(ID3D12GraphicsCommandList *list, UINT parameter, D3D12_GPU_DESCRIPTOR_HANDLE value) noexcept {
    invoke([&](State &s) { if (!s.done) {auto& c=context(s,list);const auto found=c.graphics_tables.find(parameter);
        if(found==c.graphics_tables.end() || found->second.ptr!=value.ptr)c.graphics_prepared.valid=false;
        c.graphics_tables[parameter]=value;} });
}
void compute_root(ID3D12GraphicsCommandList *list, ID3D12RootSignature *value) noexcept {
    invoke([&](State &s) { if (!s.done) { auto &c = context(s,list); if (c.compute_root != value) {c.compute_tables.clear();c.compute_prepared.valid=false;} c.compute_root = value; } });
}
void compute_table(ID3D12GraphicsCommandList *list, UINT parameter, D3D12_GPU_DESCRIPTOR_HANDLE value) noexcept {
    invoke([&](State &s) { if (!s.done) {auto& c=context(s,list);const auto found=c.compute_tables.find(parameter);
        if(found==c.compute_tables.end() || found->second.ptr!=value.ptr)c.compute_prepared.valid=false;
        c.compute_tables[parameter]=value;} });
}
namespace {
constexpr GUID signature_key{0x816bfbc4,0x67c9,0x4e74,{0xb6,0x6e,0x9a,0x6e,0x32,0xe4,0xa0,0x17}};
struct SignatureInfo {UINT stride=0,count=0,type=UINT_MAX;bool root=false;};
}
void command_signature(ID3D12CommandSignature *signature,const D3D12_COMMAND_SIGNATURE_DESC &description,bool root) noexcept {
    const SignatureInfo info{description.ByteStride,description.NumArgumentDescs,
        description.NumArgumentDescs?UINT(description.pArgumentDescs[description.NumArgumentDescs-1].Type):UINT_MAX,root};
    if(FAILED(signature->SetPrivateData(signature_key,sizeof(info),&info)))state().fail("Downstream command signature metadata failed");
}
void unsupported(const char *operation) noexcept {
    invoke([&](State &s) { if (s.active && !s.done && s.failure.empty()) s.skip(operation); });
}
void recording_failure(const char *message) noexcept { invoke([&](State& s){s.fail(message);}); }
#include "d3d12_downstream_replay_raytracing.inl"
void targets(ID3D12GraphicsCommandList *list, UINT count, const D3D12_CPU_DESCRIPTOR_HANDLE *values,
    BOOL contiguous, const D3D12_CPU_DESCRIPTOR_HANDLE *depth) noexcept {
    invoke([&](State &s) {
        if (s.done) return;
        auto &c = context(s,list); c.targets.clear(); c.depth = depth ? *depth : D3D12_CPU_DESCRIPTOR_HANDLE{};
        ComPtr<ID3D12Device> device; Check(list->GetDevice(IID_PPV_ARGS(&device)), "Downstream target device");
        const auto increment = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        for (UINT i = 0; i < count; ++i) c.targets.push_back(contiguous ? D3D12_CPU_DESCRIPTOR_HANDLE{values[0].ptr + SIZE_T(i) * increment} : values[i]);
        if(running(s) && !s.directory.empty())for(auto handle:c.targets) {
            const auto view=lookup(s,handle,true);
            s.event("\"event\":\"target\",\"list\":" + std::to_string(reinterpret_cast<uintptr_t>(list)) +
                ",\"handle\":" + std::to_string(handle.ptr) + state_evidence(s,view.resource));
        }
    });
}
void diagnostic_nested_barriers(ID3D12GraphicsCommandList *list, UINT count, const D3D12_RESOURCE_BARRIER *values) noexcept {
    if(deferred_commands_enabled.load(std::memory_order_relaxed) && !command_replay_depth)return;
    if(!enabled() || busy || (state().directory.empty() && !state().validation))return;
    invoke([&](State &s) {
        if(s.directory.empty() && !s.validation)return;
        for(UINT i=0;i<count;++i) {
            const auto &b=values[i];
            if(b.Type!=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION || b.Flags==D3D12_RESOURCE_BARRIER_FLAG_BEGIN_ONLY)continue;
            const auto &change=b.Transition;
            auto before=s.states.find(change.pResource);
            if(before==s.states.end())continue;
            auto current=before->second;
            if(auto parts=s.substates.find(change.pResource);parts!=s.substates.end() && parts->second.contains(change.Subresource))current=parts->second.at(change.Subresource);
            if(current==change.StateAfter)continue;
            auto &o=s.nested_observations[change.pResource];
            o.state={list,GetCurrentThreadId(),change.Subresource,change.StateBefore,change.StateAfter,++s.state_observation_sequence,"nested"};
            o.count=CaptureStackBackTrace(0,static_cast<DWORD>(o.stack.size()),o.stack.data(),nullptr);
        }
    });
}
std::string diagnostic_stack(void *const *addresses,USHORT count) {
    std::string result="[";
    for(USHORT i=0;i<count;++i) {
        HMODULE module=nullptr;wchar_t path[32768]{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(addresses[i]),&module);
        if(module)GetModuleFileNameW(module,path,32768);
        const auto bytes=std::filesystem::path(path).filename().u8string();
        if(i)result+=',';
        result+="{\"module\":\""+std::string(bytes.begin(),bytes.end())+"\",\"rva\":"+std::to_string(reinterpret_cast<uintptr_t>(addresses[i])-reinterpret_cast<uintptr_t>(module))+"}";
    }
    return result+"]";
}
void mirror_transition(State &s,ID3D12GraphicsCommandList *list,const D3D12_RESOURCE_BARRIER &b,bool deferred=false,UINT pending_index=UINT_MAX) {
    auto *resource=b.Transition.pResource;
    const auto part=b.Transition.Subresource;
    auto found=s.work().images.find(resource);
    if(found==s.work().images.end() || found->second.epoch!=s.epoch)return;
    if(found->second.borrowed())return;
    if(part!=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES && !found->second.initialized.contains(part))return;
    if (b.Flags != D3D12_RESOURCE_BARRIER_FLAG_NONE)
        throw std::runtime_error("Observed private resource needs split-barrier support");
    auto copied = b; copied.Transition.pResource = found->second.writable();
    if (resource == s.seed && s.branch == 0 && !s.directory.empty() && !s.captured && GetTickCount64()-s.started>=s.after) {
        void *addresses[12]{};
        const auto captured = CaptureStackBackTrace(0,12,addresses,nullptr);
        std::string trace = ",\"stack\":[";
        for (USHORT frame = 0; frame < captured; ++frame) {
            HMODULE module = nullptr;
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(addresses[frame]), &module);
            if (frame) trace += ',';
            trace += std::to_string(reinterpret_cast<uintptr_t>(addresses[frame]) - reinterpret_cast<uintptr_t>(module));
        }
        trace += ']';
        s.event("\"event\":\"seed_transition\",\"list\":" + std::to_string(reinterpret_cast<uintptr_t>(list)) +
            ",\"before\":" + std::to_string(b.Transition.StateBefore) + ",\"after\":" + std::to_string(b.Transition.StateAfter) +
            ",\"private\":" + std::to_string(found->second.current_state(part)) + ",\"subresource\":" + std::to_string(b.Transition.Subresource) + trace);
    }
    auto& image=found->second;
    declare_seed_entry(s,image,b.Transition.StateBefore);
    const auto current=image.current_state(part);
    bool matches=current==b.Transition.StateBefore;
    if(part==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES && !image.parts().empty()) {
        matches=true;
        for(UINT index:image.initialized)
            matches&=image.current_state(index)==b.Transition.StateBefore;
    }
    if (!matches) {
        s.failed_resource=resource;
        const auto shape=resource->GetDesc();
        void *failure_stack[16]{};
        const auto failure_frames=CaptureStackBackTrace(0,16,failure_stack,nullptr);
        std::string private_parts="[";
        for(UINT index:image.initialized) {
            if(private_parts.size()>1)private_parts+=',';
            private_parts+="{\"part\":"+std::to_string(index)+",\"state\":"+
                std::to_string(image.current_state(index))+"}";
        }
        std::ostringstream history;
        history << '[';
        if(const auto items=s.diagnostic_states.find(resource);items!=s.diagnostic_states.end())for(const auto &item:items->second) {
            if(history.tellp()>1)history << ',';
            const auto &value=item.state;
            history << "{\"origin\":" << std::quoted(value.origin) << ",\"sequence\":" << value.sequence << ",\"side\":" << item.side
                << ",\"list\":" << reinterpret_cast<uintptr_t>(value.list) << ",\"native_list\":" << reinterpret_cast<uintptr_t>(item.native_list)
                << ",\"part\":" << value.subresource << ",\"before\":" << value.before << ",\"after\":" << value.after << '}';
        }
        history << ']';
        logging::Checkpoint(logging::Level::error,"{\"event\":\"g3_private_state_mismatch\",\"source\":"+std::to_string(s.source)+
            ",\"epoch\":"+std::to_string(s.epoch)+",\"side\":"+std::to_string(s.branch)+",\"part\":"+std::to_string(part)+
            ",\"before\":"+std::to_string(b.Transition.StateBefore)+",\"after\":"+std::to_string(b.Transition.StateAfter)+
            ",\"private_current\":"+std::to_string(current)+",\"private_base\":"+std::to_string(image.base_state())+
            ",\"private_parts\":"+private_parts+"],\"deferred\":"+std::to_string(deferred)+",\"width\":"+std::to_string(shape.Width)+
            ",\"height\":"+std::to_string(shape.Height)+",\"mips\":"+std::to_string(shape.MipLevels)+
            ",\"arrays\":"+std::to_string(shape.DepthOrArraySize)+",\"format\":"+std::to_string(shape.Format)+
            ",\"private_origin\":\""+image.state_origin+"\",\"private_source\":"+std::to_string(image.state_source)+
            ",\"private_used_here\":"+std::to_string(image.diagnostic_use_lists.contains(native(list).Get()))+
            ",\"private_list\":"+std::to_string(reinterpret_cast<uintptr_t>(image.state_list))+
            ",\"list\":"+std::to_string(reinterpret_cast<uintptr_t>(list))+
            ",\"private_stack\":"+diagnostic_stack(image.state_stack.data(),image.state_stack_frames)+
            ",\"caller_stack\":"+diagnostic_stack(failure_stack,failure_frames)+",\"history\":"+history.str()+state_evidence(s,resource)+"}");
        std::string pending="[";
        void *caller[12]{};
        const auto caller_count=s.directory.empty()?0:CaptureStackBackTrace(0,12,caller,nullptr);
        if(!s.directory.empty())if(const auto queued=s.pending_private_barriers.find(native(list).Get());queued!=s.pending_private_barriers.end()) {
            for(UINT i=0;i<queued->second.size();++i) {
                const auto &record=queued->second[i];const auto &item=record.value;
                if(item.Type!=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION || item.Transition.pResource!=resource)continue;
                if(pending.size()>1)pending+=',';
                pending+="{\"index\":"+std::to_string(i)+",\"before\":"+std::to_string(item.Transition.StateBefore)+",\"after\":"+std::to_string(item.Transition.StateAfter)+",\"part\":"+std::to_string(item.Transition.Subresource)+",\"sequence\":"+std::to_string(record.sequence)+",\"stack\":[";
                for(USHORT frame=0;frame<record.frames;++frame) {
                    HMODULE module=nullptr;wchar_t path[32768]{};
                    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(record.stack[frame]),&module);
                    GetModuleFileNameW(module,path,32768);const auto bytes=std::filesystem::path(path).filename().u8string();
                    if(frame)pending+=',';
                    pending+="{\"module\":\""+std::string(bytes.begin(),bytes.end())+"\",\"rva\":"+std::to_string(reinterpret_cast<uintptr_t>(record.stack[frame])-reinterpret_cast<uintptr_t>(module))+"}";
                }
                pending+="]}";
            }
        }
        if(!s.directory.empty())s.event("\"event\":\"state_mismatch\",\"source\":" + std::to_string(s.source) +
            ",\"list\":" + std::to_string(reinterpret_cast<uintptr_t>(list)) + ",\"thread\":" + std::to_string(GetCurrentThreadId()) +
                ",\"private_state\":" + std::to_string(current) + ",\"private_origin\":\""+image.state_origin+"\",\"private_source\":"+std::to_string(image.state_source)+
                ",\"private_list\":"+std::to_string(reinterpret_cast<uintptr_t>(image.state_list))+",\"private_before\":"+std::to_string(image.state_before)+
                ",\"private_after\":"+std::to_string(image.state_after)+",\"private_part\":"+std::to_string(image.state_part)+
                ",\"private_pending_index\":"+std::to_string(image.state_pending_index)+",\"pending_index\":"+std::to_string(pending_index)+",\"pending\":"+pending+"]"+
                ",\"private_stack\":"+diagnostic_stack(image.state_stack.data(),image.state_stack_frames)+",\"caller_stack\":"+diagnostic_stack(caller,static_cast<USHORT>(caller_count))+state_evidence(s,resource),true);
        throw std::runtime_error("Downstream private transition mismatch before=" + std::to_string(b.Transition.StateBefore) +
            " private=" + std::to_string(current) + " after=" + std::to_string(b.Transition.StateAfter) +
            " resource=" + std::to_string(reinterpret_cast<uintptr_t>(resource)) + " side=" + std::to_string(s.branch) +
            " seed="+std::to_string(resource==s.seed)+" seed_state="+std::to_string(s.seed_state)+
            " dimension="+std::to_string(shape.Dimension)+" flags="+std::to_string(shape.Flags));
    }
    if(part==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES && image.initialized.size()!=subresources(s,resource)) {
        for(UINT index:image.initialized) {
            copied.Transition.Subresource=index;list->ResourceBarrier(1,&copied);image.set_part(index,b.Transition.StateAfter);
        }
    } else {
        list->ResourceBarrier(1, &copied);
        if(part==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES)image.reset_state(b.Transition.StateAfter);
        else image.set_part(part,b.Transition.StateAfter);
    }
    {
        image.state_source=s.source;image.state_list=list;image.state_before=b.Transition.StateBefore;image.state_after=b.Transition.StateAfter;image.state_origin=deferred?"deferred_transition":"transition";image.state_part=part;image.state_pending_index=pending_index;image.state_stack_frames=0;
        if(deferred && !s.directory.empty())if(const auto queued=s.pending_private_barriers.find(native(list).Get());queued!=s.pending_private_barriers.end() && pending_index<queued->second.size()) {
            image.state_stack=queued->second[pending_index].stack;image.state_stack_frames=queued->second[pending_index].frames;
        }
    }
    remember_state(s,resource,list,part,b.Transition.StateBefore,b.Transition.StateAfter,"private_barrier");
    touch(s, list);
}
void flush_private_barriers(State &s,ID3D12GraphicsCommandList *list) {
    const auto key=native(list).Get();
    const auto found=s.pending_private_barriers.find(key);
    if(found==s.pending_private_barriers.end())return;
    for(UINT index=0;index<found->second.size();++index) {
        const auto &barrier=found->second[index].value;
        if(barrier.Type==D3D12_RESOURCE_BARRIER_TYPE_TRANSITION)mirror_transition(s,list,barrier,true,index);
        else if(barrier.Type==D3D12_RESOURCE_BARRIER_TYPE_UAV && owns(s,barrier.UAV.pResource)) {
            auto copied=barrier;copied.UAV.pResource=mapped_read(s,barrier.UAV.pResource);list->ResourceBarrier(1,&copied);touch(s,list);
        }
    }
    if(last_branch(s)) {
        s.pending_private_barriers.erase(found);s.unmirrored_barrier_lists.erase(key);
    }
}
void defer_private_barrier(State &s,ID3D12GraphicsCommandList *list,const D3D12_RESOURCE_BARRIER &barrier) {
    if(!first_branch(s))return;
    const auto key=native(list).Get();s.unmirrored_barrier_lists.insert(key);
    State::PendingBarrier record;record.value=barrier;record.sequence=s.state_observation_sequence;
    if(!s.directory.empty() && barrier.Type==D3D12_RESOURCE_BARRIER_TYPE_TRANSITION && barrier.Transition.pResource==s.seed)
        record.frames=CaptureStackBackTrace(0,static_cast<DWORD>(record.stack.size()),record.stack.data(),nullptr);
    s.pending_private_barriers[key].push_back(record);
}
void barriers(ID3D12GraphicsCommandList *list, UINT count, const D3D12_RESOURCE_BARRIER *values) noexcept {
    ngx_cost::Scope cost(ngx_cost::replay_barriers, enabled() && !busy);
    invoke_branches([&](State &s) {
        if (s.done) return;
        for (UINT i = 0; i < count; ++i) {
            const auto &b = values[i];
            if (b.Type == D3D12_RESOURCE_BARRIER_TYPE_UAV) {
                if(running(s) && b.UAV.pResource && owns(s,b.UAV.pResource)) {
                    if(!command_replay_depth && !s.source_lists.contains(list) && !s.source_lists.contains(native(list).Get())) {
                        defer_private_barrier(s,list,b);
                        continue;
                    }
                    auto copied=b;copied.UAV.pResource=mapped_read(s,b.UAV.pResource);list->ResourceBarrier(1,&copied);touch(s,list);
                }
                continue;
            }
            if (b.Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION) continue;
            auto *resource = b.Transition.pResource;
            const UINT part=b.Transition.Subresource;
            if(first_branch(s))s.enhanced_layouts.legacy(resource,part);
            if(first_branch(s))remember_state(s,resource,list,part,b.Transition.StateBefore,b.Transition.StateAfter,"original_barrier");
            if(first_branch(s) && !s.failure.empty() && !s.failure_submission_recorded && resource==s.failed_resource) {
                const auto fields="\"event\":\"late_barrier\",\"list\":" + std::to_string(reinterpret_cast<uintptr_t>(list)) +
                    ",\"native_list\":"+std::to_string(reinterpret_cast<uintptr_t>(native(list).Get()))+
                    ",\"before\":" + std::to_string(b.Transition.StateBefore) + ",\"after\":" + std::to_string(b.Transition.StateAfter) + state_evidence(s,resource);
                s.event(fields);if(s.validation)logging::Checkpoint(logging::Level::info,"{"+fields+"}");
            }
            if(first_branch(s) && running(s) && !s.directory.empty())s.event("\"event\":\"original_barrier\",\"list\":" +
                std::to_string(reinterpret_cast<uintptr_t>(list)) + ",\"thread\":" + std::to_string(GetCurrentThreadId()) +
                ",\"before\":" + std::to_string(b.Transition.StateBefore) + ",\"after\":" + std::to_string(b.Transition.StateAfter) +
                ",\"part\":" + std::to_string(part) + state_evidence(s,resource));
            if(part==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES){s.states[resource]=b.Transition.StateAfter;s.substates.erase(resource);}
            else s.substates[resource][part]=b.Transition.StateAfter;
            if(first_branch(s) && (!s.directory.empty() || s.validation))s.state_observations[resource]={list,GetCurrentThreadId(),part,b.Transition.StateBefore,b.Transition.StateAfter,++s.state_observation_sequence,"barrier"};
            if (!running(s)) continue;
            auto found = s.work().images.find(resource);
            if (found == s.work().images.end() || found->second.epoch != s.epoch) continue;
            // A barrier-only prologue may be recorded after a dependent list.
            // Defer until this list actually consumes private images; otherwise
            // its transitions concern only the original resources.
            if(!command_replay_depth && !s.source_lists.contains(list) && !s.source_lists.contains(native(list).Get())) {
                defer_private_barrier(s,list,b);
                continue;
            }
            mirror_transition(s,list,b);
        }
    });
}
void observe_enhanced_barriers(ID3D12GraphicsCommandList*,UINT count,const D3D12_BARRIER_GROUP* groups) noexcept {
    invoke([&](State& s){if(!s.done)s.enhanced_layouts.observe(count,groups);});
}
#include "d3d12_downstream_replay_execution.inl"
bool seed_pending(unsigned long long source) noexcept {
    bool pending=false;
    invoke([&](State &s){const auto point=s.seed_points.find(source);pending=point!=s.seed_points.end() && !point->second.initialized;});
    return pending;
}
void select_seed_branches(unsigned long long source,unsigned mask) noexcept {
    invoke([&](State& s) {
        const auto found=s.seed_points.find(source);if(found==s.seed_points.end())return;
        if(!found->second.independent)return;
        if(!running(s) || s.source!=source)throw std::runtime_error("Replay branch selection belongs to another source");
        auto& point=found->second;
        if(point.initialized)throw std::runtime_error("Replay branch selection followed seed submission");
        s.demand.early_outputs(mask);
        D3D12_HEAP_PROPERTIES memory{};memory.Type=D3D12_HEAP_TYPE_DEFAULT;
        const auto shape=point.original->GetDesc();
        for(unsigned side=0;side<2;++side)if(s.demand.mask&(1u<<side)) {
            Check(s.device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&shape,D3D12_RESOURCE_STATE_COPY_DEST,
                nullptr,IID_PPV_ARGS(&point.images[side])),"Selected downstream seed texture");++s.private_allocations;
            auto& image=s.branches[side].images[point.original.Get()];image=Image{};
            image.adopt_owned(point.images[side],point.state);image.epoch=s.epoch;image.presentation=s.serial+1;
            for(UINT part=0;part<subresources(s,point.original.Get());++part)image.initialized.insert(part);
        }
    });
}
void resolve_seed(ID3D12GraphicsCommandList *list,ID3D12Resource *original,unsigned long long source,D3D12_RESOURCE_STATES submitted_state) noexcept {
    invoke([&](State &s) {
        const auto found=s.seed_points.find(source);
        if(found==s.seed_points.end())return;
        auto &point=found->second;
        if(native(original).Get()!=point.original.Get())throw std::runtime_error("Downstream seed submission has a different resource");
        if(point.initialized)throw std::runtime_error("Downstream seed submission occurred twice");
        if(deferred_commands_enabled.load(std::memory_order_relaxed)) {
            point.state=submitted_state;point.entry_known=true;s.seed_state=submitted_state;
            for(auto &branch:s.branches)if(auto image=branch.images.find(point.original.Get());image!=branch.images.end() && image->second.read()==point.images[&branch-&s.branches[0]].Get())image->second.set_base_state(submitted_state);
        }
        // Already-recorded private commands still require initialized inputs
        // after a later preparation failure. This does not resume/publish G3.
        // The private entry requirement comes from its first actual operation;
        // the original source state comes from the already-submitted NGX prefix.
        const bool any=point.images[0] || point.images[1];
        if(any)change(list,original,submitted_state,D3D12_RESOURCE_STATE_COPY_SOURCE);
        for(const auto &image:point.images)if(image) {
            list->CopyResource(image.Get(),original);
            change(list,image.Get(),D3D12_RESOURCE_STATE_COPY_DEST,point.state);
        }
        if(any)change(list,original,D3D12_RESOURCE_STATE_COPY_SOURCE,submitted_state);
        point.initialized=true;
        s.branch=0;record_stage_pixels(s,list,point.original.Get(),"seed");
        s.event("\"event\":\"seed_submitted\",\"source\":"+std::to_string(source)+
            ",\"submitted_state\":"+std::to_string(submitted_state)+",\"private_entry\":"+std::to_string(point.state));
    });
}
void host_seed(ID3D12GraphicsCommandList *list, ID3D12Resource *original,
    ID3D12Resource *host, unsigned long long source, UINT lane, UINT side, UINT mode) noexcept {
    invoke([&](State &s) {
        const auto found=s.seed_points.find(source);
        if (!running(s) || found==s.seed_points.end() || native(original).Get()!=found->second.original.Get()) return;
        const auto &point=found->second;
        s.operation = "host_seed";
        if(!point.initialized)throw std::runtime_error("Downstream host output preceded its native seed submission");
        if (side >= s.branches.size()) throw std::runtime_error("Downstream host side exceeds FramePair");
        s.branch = side;
        s.event("\"event\":\"host_seed\",\"lane\":" + std::to_string(lane) + ",\"side\":" + std::to_string(side) + ",\"display_mode\":" + std::to_string(mode));
        const auto &image=point.images[side];
        // The host return executes between the submitted NGX prefix and the
        // recorded downstream list. Use the seed-boundary state here, not the
        // final recording state already observed later on the CPU.
        const auto shape = host->GetDesc(), target = image->GetDesc();
        if (shape.Width != target.Width || shape.Height != target.Height || shape.Format != target.Format)
            throw std::runtime_error("Downstream host seed shape differs from original output");
        auto first = ngx_pixels::Change(host, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
        auto second = ngx_pixels::Change(image.Get(), point.state, D3D12_RESOURCE_STATE_COPY_DEST);
        const D3D12_RESOURCE_BARRIER before[] = {first, second}; list->ResourceBarrier(2, before);
        list->CopyResource(image.Get(), host);
        const D3D12_RESOURCE_BARRIER after[] = {
            ngx_pixels::Change(host, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON),
            ngx_pixels::Change(image.Get(), D3D12_RESOURCE_STATE_COPY_DEST, point.state)};
        list->ResourceBarrier(2, after); s.work().host_lane = static_cast<int>(lane);
    });
}
void prepare_operation(ID3D12GraphicsCommandList *list, bool compute, bool argument_dependency = false) noexcept {
    ngx_cost::Scope cost(ngx_cost::replay_before_draw, enabled() && !busy);
    invoke_branches([&](State &s) {
        if (!running(s)) return;
        s.operation = compute ? "dispatch" : "before_draw";
        Check(list->GetDevice(IID_PPV_ARGS(&s.device)), "Downstream draw device facade");
        auto &c = context(s,list); c.draw[s.branch] = false;
        if(!compute && s.branch==0 && !s.directory.empty())for(auto handle:c.targets) {
            const auto view=lookup(s,handle,true);
            s.event("\"event\":\"draw_target\",\"list\":" + std::to_string(reinterpret_cast<uintptr_t>(list)) +
                ",\"handle\":" + std::to_string(handle.ptr) + state_evidence(s,view.resource));
        }
        const auto& bound = tables(s, c, list, compute);
        bool dependent = argument_dependency;
        for(const auto& t:bound)for(const auto& [resource,image]:s.work().images) {
            if(image.epoch!=s.epoch)continue;
            const auto found=t.backing->resources.find(resource);if(found==t.backing->resources.end())continue;
            for(const auto slot:found->second)if(const auto& view=t.views[slot];t.declared[slot] && view && !view->retired() && view->resource==resource){dependent=true;break;}
        }
        if(!compute)for (auto target : c.targets) dependent |= owns(s,lookup(s, target,true).resource);
        if(!compute && c.depth.ptr)dependent|=owns(s,lookup(s,c.depth,true).resource);
        const auto writer=buffer_writer_evidence(s,c,list,bound,compute,dependent);
        record_operation_dependencies(s,c,list,bound,compute,dependent,argument_dependency);
        if (!dependent) return;
        // Check missing contracts before cloning or changing GPU state.
        if(!compute) {
            for(auto target:c.targets)(void)lookup(s,target);
            if(c.depth.ptr)(void)lookup(s,c.depth);
        }
        for(const auto& table:bound)table.uavs.for_each_set([&](UINT i) {
            if(table.views[i] && table.views[i]->kind==3 && table.views[i]->counter)
                throw unsupported_operation("Private graphics/compute UAV counter replay");
        });
        for(const auto& entry:bound)if(!entry.missing_shader_srv.empty()) {
            logging::Checkpoint(logging::Level::error,entry.missing_shader_srv);
            throw std::runtime_error("Downstream shader SRV has no live observed descriptor");
        }
        flush_private_barriers(s,list);
        ngx_cost::Scope prepare_cost(ngx_cost::replay_prepare_draw);
        Drawing draw=drawing(s); draw.tables = bound;
        // Preserve pre-draw contents: blending and partial writes must start
        // from the same original version, not from the already-drawn result.
        if(!compute)for (auto target : c.targets) {
            const auto &v = lookup(s, target);
            // Rendering requires RENDER_TARGET for the exact RTV subresources.
            // Recording-order metadata can still describe the prior frame when
            // the engine defers this list's initial barriers to a prologue.
            clone(s, list, v.resource, private_entry_state(s, v.resource), &v.writes());
        }
        if (!compute && c.depth.ptr) { const auto &v = lookup(s, c.depth); clone(s, list, v.resource, private_entry_state(s, v.resource)); }
        // Retired, unused slots still occur in bound descriptor tables. Copy
        // their immutable descriptor bytes; never dereference or clone them.
        for (auto &t : draw.tables)t.uavs.for_each_set([&](UINT i) {
            const auto &v=t.views[i];if(!v || v->retired() || v->kind!=3 || !v->resource)return;
            const auto original_state=private_entry_state(s,v->resource);
            if(s.validation && s.branch==0 && (original_state&(D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE)) && s.reported_uav_reads.insert(v->resource).second) {
                const auto shape=v->resource->GetDesc();
                logging::Checkpoint(logging::Level::info,"{\"event\":\"g3_bound_uav_in_read_state\",\"source\":"+std::to_string(s.source)+
                    ",\"resource\":"+std::to_string(reinterpret_cast<uintptr_t>(v->resource))+",\"list\":"+std::to_string(reinterpret_cast<uintptr_t>(list))+
                    ",\"state\":"+std::to_string(original_state)+",\"format\":"+std::to_string(shape.Format)+",\"width\":"+std::to_string(shape.Width)+",\"height\":"+std::to_string(shape.Height)+"}");
            }
            const bool first_writer=!owns(s,v->resource);
            clone(s, list, v->resource, private_entry_state(s, v->resource), &v->writes());
            if(!writer.empty() && v->resource->GetDesc().Dimension==D3D12_RESOURCE_DIMENSION_BUFFER) {
                auto& image=s.work().images.at(v->resource);image.diagnostic_writer=writer;
                if(first_writer)image.diagnostic_first_writer=writer;
            }
        });
        // Only this branch's private resources need subresource preparation.
        // Reuse the existing reverse index instead of scanning the shader's
        // potentially unbounded SRV declaration range on every operation.
        for(const auto &t:draw.tables)for(const auto& [resource,image]:s.work().images) {
            if(image.epoch!=s.epoch)continue;
            const auto found=t.backing->resources.find(resource);if(found==t.backing->resources.end())continue;
            for(const auto i:found->second) {
                const auto& v=t.views[i];
                if(!t.declared[i] || !v || v->retired() || v->kind!=2 || v->resource!=resource)continue;
                std::map<UINT,D3D12_RESOURCE_STATES> selected;
                for(UINT part:d3d12_replay_resource_parts::reads(v->resource->GetDesc(),v->implicit?nullptr:&v->srv,subresources(s,v->resource)))
                    if(!image.initialized.contains(part))selected[part]=s.substates[v->resource].contains(part)?s.substates[v->resource].at(part):private_entry_state(s,v->resource);
                if(!selected.empty())clone(s,list,v->resource,private_entry_state(s,v->resource),&selected);
            }
        }
        // Interleaved private/native operations consume shared inputs at the
        // same point after the same native barriers. Preparing every bound SRV
        // changes unused bindless entries as well as duplicating valid setup.
        if(command_replay_depth && !interleaved_commands_depth)for(const auto& table:draw.tables)table.declared.for_each_set([&](UINT i) {
            if(const auto& view=table.views[i];view && view->kind==2 && view->resource && !owns(s,view->resource)) {
                const auto shape=view->resource->GetDesc();
                if(native_common_shader_read(s,view->resource,shape))return;
                for(UINT part:d3d12_replay_resource_parts::reads(shape,view->implicit?nullptr:&view->srv,subresources(s,view->resource)))
                    borrow(s,list,view->resource,part,compute?D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE:
                        D3D12_RESOURCE_STATES(D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE));
            }
        });
        prepare_private_descriptors(s,c,draw,compute);
        if (!compute && !c.targets.empty()) {
            ensure_heap(s,draw.render,draw.render_offset,D3D12_DESCRIPTOR_HEAP_TYPE_RTV,static_cast<UINT>(c.targets.size()));
            const auto start = descriptor_cpu(s,draw.render.Get(),draw.render_offset);
            const auto increment = s.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            for (UINT i = 0; i < c.targets.size(); ++i) {
                const D3D12_CPU_DESCRIPTOR_HANDLE target{start.ptr + SIZE_T(i) * increment};
                create(s, lookup(s, c.targets[i]), target); draw.targets.push_back(target);
            }
        }
        if (!compute && c.depth.ptr) {
            ensure_heap(s,draw.depth,draw.depth_offset,D3D12_DESCRIPTOR_HEAP_TYPE_DSV,1);
            draw.dsv = descriptor_cpu(s,draw.depth.Get(),draw.depth_offset); create(s, lookup(s, c.depth), draw.dsv);
        }
        s.work().drawings.push_back(std::move(draw)); c.draw[s.branch] = true; touch(s, list);
    });
}
struct IndirectCall {
    ID3D12CommandSignature *signature;UINT count;ID3D12Resource *arguments;UINT64 argument_offset;ID3D12Resource *count_buffer;UINT64 count_offset;
};
void repeat_operation(ID3D12GraphicsCommandList *list, bool compute, bool indexed, UINT count, UINT instances,
    UINT start, INT base, UINT first_instance, const IndirectCall *indirect = nullptr) noexcept {
    ngx_cost::Scope cost(ngx_cost::replay_after_draw, enabled() && !busy);
    invoke_branches([&](State &s) {
        if (!running(s)) return;
        auto &c = context(s,list); if (!c.draw[s.branch]) return; c.draw[s.branch] = false;
        const auto &draw = s.work().drawings.back();
        if(s.validation) {
            const auto mark=[&](ID3D12Resource* resource,const char* use){if(owns(s,resource)){auto& image=s.work().images.at(resource);image.diagnostic_use_lists.insert(native(list).Get());remember_state(s,resource,list,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,image.base_state(),image.base_state(),use);}};
            for(const auto& t:draw.tables)for(UINT i=0;i<t.views.size();++i)if(t.declared[i] && t.views[i])mark(t.views[i]->resource,t.views[i]->kind==2?"private_srv_use":"private_uav_use");
            if(!compute){for(auto target:c.targets)mark(lookup(s,target).resource,"private_rtv_use");if(c.depth.ptr)mark(lookup(s,c.depth).resource,"private_dsv_use");}
        }
        if(s.validation && compute && !s.reported_first_private_dispatch) {
            std::string bindings="[";
            for(const auto& t:draw.tables) {
                if(bindings.size()>1)bindings+=',';
                const auto first=t.views.empty()?std::shared_ptr<View>{}:t.views[0];
                bindings+="{\"parameter\":"+std::to_string(t.parameter)+",\"offset\":"+std::to_string(t.offset)+
                    ",\"count\":"+std::to_string(t.views.size())+",\"first_kind\":"+std::to_string(first?first->kind:0)+
                    ",\"first_resource\":"+std::to_string(reinterpret_cast<uintptr_t>(first?first->resource:nullptr))+
                    ",\"first_mirror\":"+std::to_string(first && first->descriptor?first->descriptor->cpu().ptr:0)+"}";
            }
            logging::Checkpoint(logging::Level::info,"{\"event\":\"g3_first_private_dispatch_bindings\",\"source\":"+std::to_string(s.source)+
                ",\"list\":"+std::to_string(reinterpret_cast<uintptr_t>(list))+
                ",\"pipeline\":"+std::to_string(reinterpret_cast<uintptr_t>(c.program_source))+
                ",\"reflection_status\":"+std::to_string(static_cast<unsigned>(c.program?c.program->status:E_NOINTERFACE))+
                ",\"shader_bindings\":"+std::to_string(c.program?c.program->bindings.size():0)+
                ",\"heap\":"+std::to_string(reinterpret_cast<uintptr_t>(draw.shader?native(draw.shader.Get()).Get():nullptr))+
                ",\"cpu\":"+std::to_string(draw.shader?descriptor_cpu(s,native(draw.shader.Get()).Get(),draw.shader_offset).ptr:0)+
                ",\"gpu\":"+std::to_string(draw.shader?descriptor_gpu(s,draw.shader.Get(),draw.shader_offset).ptr:0)+",\"tables\":"+bindings+"]}");
            s.reported_first_private_dispatch=true;
        }
        bind_operation_descriptors(s,c,draw,list,compute);
        if(!compute)list->OMSetRenderTargets(static_cast<UINT>(draw.targets.size()), draw.targets.data(), FALSE, draw.dsv.ptr ? &draw.dsv : nullptr);
        if(indirect && command_replay_depth) {
            if(!owns(s,indirect->arguments))borrow(s,list,indirect->arguments,0,D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
            if(indirect->count_buffer && !owns(s,indirect->count_buffer))borrow(s,list,indirect->count_buffer,0,D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
        }
        if(indirect)list->ExecuteIndirect(indirect->signature,indirect->count,mapped_read(s,indirect->arguments),indirect->argument_offset,
            mapped_read(s,indirect->count_buffer),indirect->count_offset);
        else if(compute)list->Dispatch(count,instances,start);
        else if (indexed) list->DrawIndexedInstanced(count, instances, start, base, first_instance);
        else list->DrawInstanced(count, instances, start, first_instance);
        if(s.capture_stages && s.branch==0 && !s.directory.empty() && !s.capture_count) {
            std::set<ID3D12Resource*> outputs;
            if(compute)for(const auto& t:draw.tables)for(UINT i=0;i<t.views.size();++i)
                if(t.declared[i] && t.views[i] && !t.views[i]->retired() && t.views[i]->kind==3 && t.views[i]->resource)
                    outputs.insert(t.views[i]->resource);
            if(!compute)for(auto handle:c.targets)outputs.insert(lookup(s,handle).resource);
            for(auto* output:outputs)record_stage_pixels(s,list,output,compute?"dispatch":"draw");
        }
        restore(list, c); if(indirect)++s.work().indirects;else if(compute)++s.work().dispatches;else ++s.work().draws;
        if(last_branch(s))release_borrows(s,list);
    });
}
void before_indirect(ID3D12GraphicsCommandList *list,ID3D12CommandSignature *signature,ID3D12Resource *arguments,ID3D12Resource *count) noexcept {
    bool active=false,compute=false,argument_dependency=false;
    invoke([&](State &s) {
        if(!running(s))return;
        s.operation="ExecuteIndirect";
        context(s,list).draw.fill(false);
        SignatureInfo info;UINT size=sizeof(info);
        if(FAILED(signature->GetPrivateData(signature_key,&size,&info)))throw std::runtime_error("Downstream indirect command signature creation was not observed");
        // Plain draw/dispatch payloads contain no GPU addresses or root state.
        // More complex signatures require their actual state contract first.
        if(info.count!=1 || info.root || info.type>D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH)
            throw unsupported_operation("ExecuteIndirect root/binding argument remapping");
        compute=info.type==D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH;
        for(auto &w:s.branches) {
            s.branch=static_cast<unsigned>(&w-s.branches.data());
            if(!(s.demand.mask&(1u<<s.branch)))continue;
            argument_dependency|=owns(s,arguments) || owns(s,count);
        }
        s.branch=0;active=true;
        if(!s.directory.empty() && !s.indirect_reported) {
            s.event("\"event\":\"indirect_signature\",\"type\":"+std::to_string(info.type)+",\"stride\":"+std::to_string(info.stride)+
                ",\"private_arguments\":"+(argument_dependency?"true":"false"),true);s.indirect_reported=true;
        }
    });
    if(active)prepare_operation(list,compute,argument_dependency);
}
void after_indirect(ID3D12GraphicsCommandList *list,ID3D12CommandSignature *signature,UINT count,ID3D12Resource *arguments,
    UINT64 argument_offset,ID3D12Resource *count_buffer,UINT64 count_offset) noexcept {
    if(!enabled() || busy)return;
    SignatureInfo info;UINT size=sizeof(info);
    if(FAILED(signature->GetPrivateData(signature_key,&size,&info)))return;
    const IndirectCall call{signature,count,arguments,argument_offset,count_buffer,count_offset};
    repeat_operation(list,info.type==D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH,false,0,0,0,0,0,&call);
}
void before_draw(ID3D12GraphicsCommandList *list) noexcept {prepare_operation(list,false);}
void dispatch(ID3D12GraphicsCommandList *list) noexcept {prepare_operation(list,true);}
void after_dispatch(ID3D12GraphicsCommandList *list,UINT x,UINT y,UINT z) noexcept {repeat_operation(list,true,false,x,y,z,0,0);}
void diagnostic_after_original(ID3D12GraphicsCommandList* list) noexcept {
    invoke([&](State& s){record_stage_references(s,list);});
}
void after_draw(ID3D12GraphicsCommandList *list,bool indexed,UINT count,UINT instances,UINT start,INT base,UINT first_instance) noexcept {
    repeat_operation(list,false,indexed,count,instances,start,base,first_instance);
}
void clear_target(ID3D12GraphicsCommandList *list, D3D12_CPU_DESCRIPTOR_HANDLE target,
    const FLOAT *color, UINT count, const D3D12_RECT *rects) noexcept {
    invoke_branches([&](State &s) {
        if (!running(s)) return;
        const auto &v = lookup(s, target,true); if (!owns(s,v.resource)) return;
        (void)lookup(s,target);
        s.operation="clear_target";
        flush_private_barriers(s,list);
        clone(s,list,v.resource,private_entry_state(s,v.resource),&v.writes());
        Drawing draw=drawing(s); ensure_heap(s,draw.render,draw.render_offset,D3D12_DESCRIPTOR_HEAP_TYPE_RTV,1);
        auto to = descriptor_cpu(s,draw.render.Get(),draw.render_offset); create(s, v, to);
        list->ClearRenderTargetView(to, color, count, rects);
        s.work().drawings.push_back(std::move(draw)); ++s.work().clears; touch(s, list);
    });
}
void clear_depth(ID3D12GraphicsCommandList *list, D3D12_CPU_DESCRIPTOR_HANDLE target,
    D3D12_CLEAR_FLAGS flags, FLOAT depth, UINT8 stencil, UINT count, const D3D12_RECT *rects) noexcept {
    invoke_branches([&](State &s) {
        if (!running(s)) return;
        const auto &v = lookup(s, target,true); if (!owns(s,v.resource)) return;
        (void)lookup(s,target);
        s.operation="clear_depth";
        flush_private_barriers(s,list);
        clone(s,list,v.resource,private_entry_state(s,v.resource));
        Drawing draw=drawing(s); ensure_heap(s,draw.depth,draw.depth_offset,D3D12_DESCRIPTOR_HEAP_TYPE_DSV,1);
        auto to = descriptor_cpu(s,draw.depth.Get(),draw.depth_offset); create(s, v, to);
        list->ClearDepthStencilView(to, flags, depth, stencil, count, rects);
        s.work().drawings.push_back(std::move(draw)); ++s.work().clears; touch(s, list);
    });
}
void before_copy(ID3D12GraphicsCommandList *list, ID3D12Resource *destination, ID3D12Resource *source) noexcept {
    invoke_branches([&](State &s) {
        if(!running(s))return;
        const bool source_owned=owns(s,source),destination_owned=owns(s,destination);
        // Unrelated engine transfers remain native. They do not need a heap
        // classification (reserved resources have no single heap to query).
        if(!source_owned && !destination_owned)return;
        // READBACK is a CPU terminal sink, never a GPU-readable downstream
        // image. Its native write stays in the original game command list.
        if(d3d12_replay_resource_parts::cpu_readback(destination,(source_owned?1u:0u)|(destination_owned?2u:0u))) {
            if(!s.readback_sink_reported){logging::Write(logging::Level::info,"Downstream replay: native CPU readback sink preserved; no private readback copy");s.readback_sink_reported=true;}
            return;
        }
        {
            const bool first_writer=!destination_owned;
            const auto writer=s.validation?copy_writer_evidence(s,list,destination,source):std::string{};
                flush_private_barriers(s,list);
            clone(s, list, destination, private_entry_state(s, destination));
            if(!writer.empty()){auto& image=s.work().images.at(destination);image.diagnostic_writer=writer;if(first_writer)image.diagnostic_first_writer=writer;}
        }
    });
}
void copy_texture(ID3D12GraphicsCommandList *list, const D3D12_TEXTURE_COPY_LOCATION *destination,
    UINT x, UINT y, UINT z, const D3D12_TEXTURE_COPY_LOCATION *source, const D3D12_BOX *box) noexcept {
    invoke_branches([&](State &s) {
        if (!running(s) || !owns(s,destination->pResource)) return;
        auto to = *destination, from = *source;
        if(command_replay_depth && !owns(s,from.pResource))borrow(s,list,from.pResource,
            from.Type==D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX?from.SubresourceIndex:0,D3D12_RESOURCE_STATE_COPY_SOURCE);
        to.pResource = mapped_write(s, to.pResource); from.pResource = mapped_read(s, from.pResource);
        list->CopyTextureRegion(&to, x, y, z, &from, box); ++s.work().copies; touch(s, list);
        if(last_branch(s))release_borrows(s,list);
    });
}
void copy_resource(ID3D12GraphicsCommandList *list, ID3D12Resource *destination, ID3D12Resource *source) noexcept {
    invoke_branches([&](State &s) {
        if (!running(s) || !owns(s,destination)) return;
        if(command_replay_depth && !owns(s,source))for(UINT part=0;part<subresources(s,source);++part)borrow(s,list,source,part,D3D12_RESOURCE_STATE_COPY_SOURCE);
        list->CopyResource(mapped_write(s, destination), mapped_read(s, source)); ++s.work().copies; touch(s, list);
        if(last_branch(s))release_borrows(s,list);
    });
}
void copy_buffer(ID3D12GraphicsCommandList *list,ID3D12Resource *destination,UINT64 destination_offset,
    ID3D12Resource *source,UINT64 source_offset,UINT64 size) noexcept {
    invoke_branches([&](State &s){if(running(s) && owns(s,destination)) {
        if(command_replay_depth && !owns(s,source))borrow(s,list,source,0,D3D12_RESOURCE_STATE_COPY_SOURCE);
        list->CopyBufferRegion(mapped_write(s,destination),destination_offset,mapped_read(s,source),source_offset,size);++s.work().copies;touch(s,list);
        if(last_branch(s))release_borrows(s,list);
    }});
}
#include "d3d12_downstream_replay_writes.inl"
#include "d3d12_downstream_presentation.inl"
void submitted(ID3D12CommandQueue *queue, UINT count, ID3D12CommandList *const *lists) noexcept {
    invoke([&](State &s) {
        if((!s.directory.empty() || s.validation) && !s.failure.empty() && !s.failure_submission_recorded && s.failed_resource) {
            bool relevant=false;
            for(UINT i=0;i<count;++i)relevant|=s.lists.contains(lists[i]) || s.lists.contains(native(lists[i]).Get());
            if(relevant) {
            std::string ids="[";
            for(UINT i=0;i<count;++i){if(i)ids+=',';ids+=std::to_string(reinterpret_cast<uintptr_t>(lists[i]));}
            const auto fields="\"event\":\"failed_frame_submission\",\"lists\":"+ids+"]"+state_evidence(s,s.failed_resource);
            s.event(fields,true);if(s.validation)logging::Checkpoint(logging::Level::info,"{"+fields+"}");
            s.failure_submission_recorded=true;
            }
        }
        if (!running(s)) return;
        for (UINT i = 0; i < count; ++i) {
            const auto actual = native(lists[i]);
            bool found = s.lists.contains(lists[i]) || s.lists.contains(actual.Get());
            if (!found) for (auto *list : s.lists) if (native(list).Get() == actual.Get()) { found = true; break; }
            bool unmirrored=s.unmirrored_barrier_lists.contains(lists[i]) || s.unmirrored_barrier_lists.contains(actual.Get());
            if(!unmirrored)for(auto *list:s.unmirrored_barrier_lists)if(native(list).Get()==actual.Get()){unmirrored=true;break;}
            if(!s.directory.empty())s.event("\"event\":\"replay_submission\",\"list\":"+std::to_string(reinterpret_cast<uintptr_t>(lists[i]))+
                ",\"index\":"+std::to_string(i)+",\"count\":"+std::to_string(count)+",\"private_work\":"+std::to_string(found)+",\"unmirrored_barriers\":"+std::to_string(unmirrored));
            // Barrier-only lists act on original resources; no private command
            // consumes their bindings. A later first private use in that same
            // list, however, needs its deferred initial states resolved.
            if(unmirrored && (s.source_lists.contains(lists[i]) || s.source_lists.contains(actual.Get())))
                throw std::runtime_error("Downstream private list has unresolved initial barriers before its first private use");
            if (!found) continue;
            use_queue(s,queue);
        }
    });
}
namespace {
#include "d3d12_downstream_replay_pixels.inl"
}
#include "d3d12_downstream_scene.inl"
void finish(ID3D12CommandQueue *queue,ID3D12Resource *resource,final_boundary boundary) noexcept {
    ngx_cost::Scope cost(ngx_cost::replay_finish, enabled() && !busy);
    invoke([&](State &s) {
        if(!s.directory.empty())++s.finish_calls;
        if(!running(s))return;
        s.operation="finish";
        auto backbuffer=native(resource);
        if(!s.queue)throw std::runtime_error("Downstream private commands have no observed queue submission");
        use_presentation_queue(s,queue);
        final_frame frame;frame.source=s.source;frame.serial=++s.serial;frame.replayed_mask=s.demand.mask;
        for(unsigned branch=0;branch<s.branches.size();++branch) {
            const auto found=s.branches[branch].images.find(backbuffer.Get());
            if(found==s.branches[branch].images.end() || found->second.epoch!=s.epoch)
                throw std::runtime_error("Actual final buffer was not reached by downstream side="+std::to_string(branch));
            const auto& image=found->second;
            frame.surfaces[branch]=image.publish();
        }
        if(!s.directory.empty() && !s.captured && GetTickCount64()-s.started>=s.after)capture(s,backbuffer.Get(),boundary);
        retire_private_frame(s,queue);s.published=std::move(frame);s.active=false;
        if(s.new_table_cache_entries) {
            std::erase_if(s.binding_cache,[&](const auto& entry){return entry.second.last_serial<s.serial;});
            std::erase_if(s.table_cache,[&](const auto& entry){if(entry.second->last_serial>=s.serial)return false;unwatch_resources(s,*entry.second);return true;});
            std::erase_if(s.table_backings,[](const auto& entry){return entry.second.expired();});
            s.new_table_cache_entries=false;
        }
        operation_trace::publish(s.source,s.serial);
        const auto now=GetTickCount64();
        if(publishing() && (!s.last_progress || now-s.last_progress>=30000)) {
            UINT64 snapshot_heaps=0,snapshot_heaps_created=0,snapshots=0;
            for(unsigned type=0;type<4;++type) {
                snapshot_heaps+=failure_context::capture_pool_live[type].load(std::memory_order_relaxed);
                snapshot_heaps_created+=failure_context::capture_pool_created[type].load(std::memory_order_relaxed);
                snapshots+=failure_context::capture_descriptor_live[type].load(std::memory_order_relaxed);
            }
            logging::Write(logging::Level::info,"Downstream replay progress: completed="+std::to_string(s.serial)+
                ", source="+std::to_string(s.source)+", seeds="+std::to_string(s.seed_points.size())+
                ", private_allocations="+std::to_string(s.private_allocations)+", retained="+std::to_string(s.retired.size())+", scene_sources="+std::to_string(s.scene_sources)+", table_slots_resolved="+std::to_string(s.table_slots_resolved)+
                ", table_cache_hits="+std::to_string(s.table_cache_hits)+", private_descriptor_versions="+std::to_string(s.private_descriptor_versions)+
                ", private_descriptor_reuses="+std::to_string(s.private_descriptor_reuses)+", descriptor_pages="+std::to_string(s.descriptor_allocations)+
                ", snapshot_native_heaps="+std::to_string(snapshot_heaps)+", snapshot_heaps_created="+std::to_string(snapshot_heaps_created)+", live_snapshots="+std::to_string(snapshots)+
                ", early_mask="+std::to_string(s.demand.early)+", replay_mask="+std::to_string(s.demand.mask)+
                ", draws_a="+std::to_string(s.branches[0].draws)+", draws_b="+std::to_string(s.branches[1].draws)+
                ", dispatches_a="+std::to_string(s.branches[0].dispatches)+", dispatches_b="+std::to_string(s.branches[1].dispatches)+
                ", enhanced_copy_bridges="+std::to_string(s.enhanced_copy_bridges));
            s.last_progress=now;
        }
        if(!publishing() && s.captured) {
            s.done=true;
            // The finite readback completed the queue before this release.
            for(auto &w:s.branches)w.images.clear();
            s.contexts.clear();s.table_cache.clear();s.table_backings.clear();s.cpu_table_heaps.reset();s.binding_cache.clear();s.resource_tables.clear();s.descriptors.clear();s.states.clear();
        }
    });
}
void presentation_boundary_changed() noexcept {
    invoke([](State& s){
        if(!s.failure.empty())return;
        const auto source=s.source;const bool discarded=s.active;
        discard_private_frame(s);s.presentation_transition=static_cast<bool>(s.queue);
        logging::Checkpoint(logging::Level::info,
            "{\"event\":\"postfx_presentation_owner_changed\",\"source\":"+std::to_string(source)+
            ",\"retired_serial\":"+std::to_string(s.serial)+",\"discarded_inflight_frame\":"+
            (discarded?"true":"false")+",\"cpu_wait\":false,\"native_history_reset\":false}");
    });
}
void session_boundary_changed() noexcept {
    invoke([](State& s){
        const auto source=s.source;const bool discarded=s.active;
        discard_private_frame(s);s.presentation_transition=false;
        logging::Checkpoint(logging::Level::info,
            "{\"event\":\"postfx_session_boundary_changed\",\"source\":"+std::to_string(source)+
            ",\"retired_serial\":"+std::to_string(s.serial)+",\"discarded_inflight_frame\":"+
            (discarded?"true":"false")+",\"cpu_wait\":false,\"native_history_reset\":false}");
    });
}
void complete_presentation() noexcept {
    configure_operation_statistics();
    if(!operation_trace::requested.load(std::memory_order_relaxed) && !operation_trace::statistics::enabled.load(std::memory_order_relaxed))return;
    invoke([](State& s){operation_trace::present({},s.failure);});
}
void present(IDXGISwapChain *swap_chain) noexcept {
    if(!enabled())return;
    invoke([&](State &s){if(!s.directory.empty())++s.native_presents;});
    if(defer_present_finish.load(std::memory_order_acquire))return;
    ComPtr<IDXGISwapChain3> swap;
    if(FAILED(swap_chain->QueryInterface(IID_PPV_ARGS(&swap))))return;
    ComPtr<ID3D12Resource> buffer;
    if(FAILED(swap->GetBuffer(swap->GetCurrentBackBufferIndex(),IID_PPV_ARGS(&buffer))))return;
    ComPtr<ID3D12CommandQueue> queue;
    invoke([&](State &s){queue=s.queue;});
    if(queue)finish(queue.Get(),buffer.Get());
}
}
