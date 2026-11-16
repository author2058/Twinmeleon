#pragma once
#include <d3d12.h>
#include <dxgi1_4.h>
#include <atomic>
#include <array>
#include <wrl/client.h>
#include <string>
#include <utility>
#include <span>
#include <stdexcept>
#include "d3d12_replay_compatibility.hpp"
#include "d3d12_replay_operation_trace.hpp"
#include "d3d12_replay_failure.hpp"

// Opt-in downstream replay. Selection follows actual resource dependencies,
// never PSO IDs. Raw pixels are read only for the explicit finite diagnostic.
namespace twinmeleon::downstream_replay {
// Only a failed optional private frame uses this boundary. Other runtime
// errors keep their original exception and are not treated as unavailable.
class frame_unavailable : public std::runtime_error {public:using std::runtime_error::runtime_error;};
using NativeRecordingResolver=ID3D12GraphicsCommandList*(*)(ID3D12GraphicsCommandList*);
inline std::atomic<NativeRecordingResolver> native_recording_resolver=nullptr;
using SubmittedStateResolver=bool(*)(ID3D12Resource*,UINT,D3D12_RESOURCE_STATES*);
inline std::atomic<SubmittedStateResolver> submitted_state_resolver=nullptr;
using UniformSubmittedStateResolver=bool(*)(ID3D12Resource*,D3D12_RESOURCE_STATES*);
inline std::atomic<UniformSubmittedStateResolver> uniform_submitted_state_resolver=nullptr;
using CommandCaptureReset=void(*)(ID3D12GraphicsCommandList*,ID3D12PipelineState*);
inline std::atomic<CommandCaptureReset> command_capture_reset=nullptr;
inline std::atomic<bool> deferred_commands_enabled=false;
// Keep CPU metadata while post effects are enabled, including audience-output
// pauses, without recording commands or allocating GPU descriptor snapshots.
inline std::atomic<bool> retain_cpu_metadata=false;
struct recovered_render_target {
    Microsoft::WRL::ComPtr<ID3D12Resource> resource;
    D3D12_RENDER_TARGET_VIEW_DESC description{};
    D3D12_DEPTH_STENCIL_VIEW_DESC depth_description{};
    UINT kind=4;
    bool description_known=true;
    bool implicit=false;
};
using RenderTargetResolver=bool(*)(ID3D12Device*,D3D12_CPU_DESCRIPTOR_HANDLE,D3D12_DESCRIPTOR_HEAP_TYPE,recovered_render_target&);
inline std::atomic<RenderTargetResolver> render_target_resolver=nullptr;
// Independent scene inputs keep this frame alive through ReShade boundaries.
// Only branches changed by this source's actual host returns are replayed.
inline std::atomic<bool> defer_present_finish=false;
inline thread_local UINT current_present_flags=UINT_MAX;
inline constexpr unsigned long long scene_source_bit=1ULL<<52; // Exact in diagnostic JSON numbers.
using DependencyDiagnostic=std::string(*)(ID3D12Resource*);
inline std::atomic<DependencyDiagnostic> dependency_diagnostic=nullptr;
using AddressDependency=bool(*)(D3D12_GPU_VIRTUAL_ADDRESS);
inline std::atomic<AddressDependency> address_dependency=nullptr;
inline thread_local unsigned command_replay_depth=0;
inline thread_local unsigned interleaved_commands_depth=0;
struct interleaved_commands_scope {
    interleaved_commands_scope() noexcept {++interleaved_commands_depth;}
    ~interleaved_commands_scope(){--interleaved_commands_depth;}
};
struct command_replay_scope {
    command_replay_scope() noexcept {++command_replay_depth;}
    ~command_replay_scope(){--command_replay_depth;}
};
inline thread_local unsigned public_observation_depth = 0;
struct public_observation_scope {
    const bool owner;
    public_observation_scope() noexcept : owner(public_observation_depth++ == 0 &&
        (!deferred_commands_enabled.load(std::memory_order_relaxed) || command_replay_depth)) {}
    ~public_observation_scope() { --public_observation_depth; }
};
inline thread_local unsigned native_evaluation_depth = 0;
struct native_evaluation_scope {
    native_evaluation_scope() noexcept {++native_evaluation_depth;}
    ~native_evaluation_scope(){--native_evaluation_depth;}
};
inline thread_local unsigned native_presentation_depth=0;
struct native_presentation_scope {
    native_presentation_scope() noexcept {++native_presentation_depth;}
    ~native_presentation_scope(){--native_presentation_depth;}
};
bool enabled() noexcept;
void configure(bool) noexcept;
// Resume after an explicit output pause, retiring earlier private GPU uses.
// Begin a fresh recording period; preserve CPU metadata and native/plugin history.
std::string restart_recording();
using DescriptorContentReceiver=void(*)(void*,SIZE_T,UINT,ID3D12Resource*,UINT64);
// Adopt the current catalog before enabling a new legacy consumer. Publication
// is excluded until the receiver's ready flag has been released.
bool handoff_descriptor_contents(DescriptorContentReceiver,void*,std::atomic_bool&) noexcept;
bool publishing() noexcept;
// Explicit finite diagnostic; reads Twinmeleon.ini at the time of the command.
std::string request_pixel_capture(const std::wstring& configuration);
struct pixel_capture_receipt {
    std::string directory,error;
    unsigned long long completed=0,target=0;
    bool active=false,finished=false;
};
pixel_capture_receipt read_pixel_capture_receipt();
void diagnostic_present_boundary(bool runtime) noexcept;
bool diagnostic_output_boundary_enabled() noexcept;
void diagnostic_output_boundary(unsigned long long, ID3D12Resource *, long long) noexcept;
class image_surface {
    Microsoft::WRL::ComPtr<ID3D12Resource> resource_;
    D3D12_RESOURCE_STATES state_=D3D12_RESOURCE_STATE_COMMON;
public:
    image_surface()=default;
    image_surface(Microsoft::WRL::ComPtr<ID3D12Resource> resource,D3D12_RESOURCE_STATES state):resource_(std::move(resource)),state_(state) {}
    const auto& resource() const noexcept { return resource_; }
    D3D12_RESOURCE_STATES state() const noexcept { return state_; }
};
struct final_frame {
    std::array<image_surface,2> surfaces;
    unsigned long long source = 0, serial = 0;
    unsigned replayed_mask = 3;
};
struct output_health { bool failed=false;std::string error; };
// A same-frame view at a public scene boundary. Unlike finish(), this neither
// retires the frame nor stops observation of the game's later commands.
struct boundary_frame : final_frame { unsigned long long epoch = 0; unsigned replay_mask = 3; std::string unavailable; };
bool scene_boundary(ID3D12CommandQueue *,ID3D12Resource *,boundary_frame &,std::string &) noexcept;
bool snapshot_scene(ID3D12GraphicsCommandList *,ID3D12Resource *,D3D12_RESOURCE_STATES,boundary_frame &,std::string &) noexcept;
bool return_scene(ID3D12GraphicsCommandList *,ID3D12Resource *,const boundary_frame &,
    const std::array<ID3D12Resource *,2> &,unsigned mask,std::string &,bool source_effects=false) noexcept;
// Called before borrowing the final surface through D3D11On12. No CPU wait or
// framebuffer readback occurs unless the explicit finite diagnostic is enabled.
enum class final_boundary {runtime_overlay,application_present};
void finish(ID3D12CommandQueue *, ID3D12Resource *,final_boundary=final_boundary::runtime_overlay) noexcept;
void complete_presentation() noexcept;
// A real/physical presentation owner change invalidates only its in-flight
// private frame. Native/plugin history and reusable metadata remain intact.
void presentation_boundary_changed() noexcept;
// Explicit host selection/unload cancels its private frame, not native history
// or continuous metadata. It grants no cross-queue handoff permission.
void session_boundary_changed() noexcept;
bool latest(final_frame &,output_health* = nullptr) noexcept;
void forget(ID3D12Resource *) noexcept;
// Before ResizeBuffers: retire private uses and release only these buffers.
// Other resource/descriptor metadata and reusable private images remain valid.
std::string retire_swapchain_buffers(std::span<ID3D12Resource* const>);
void created(ID3D12Resource *,D3D12_RESOURCE_STATES) noexcept;
void retire_device(ID3D12Device *) noexcept;
void view(ID3D12Device *, D3D12_CPU_DESCRIPTOR_HANDLE, UINT kind, ID3D12Resource *, ID3D12Resource *, const void *) noexcept;
void copy_views(ID3D12Device *, UINT, const D3D12_CPU_DESCRIPTOR_HANDLE *, const UINT *,
    UINT, const D3D12_CPU_DESCRIPTOR_HANDLE *, const UINT *, D3D12_DESCRIPTOR_HEAP_TYPE) noexcept;
void reset(ID3D12GraphicsCommandList *) noexcept;
void pipeline(ID3D12GraphicsCommandList *,ID3D12PipelineState *) noexcept;
void alias(ID3D12GraphicsCommandList *from, ID3D12GraphicsCommandList *to) noexcept;
void descriptor_heap(ID3D12DescriptorHeap *) noexcept;
void heaps(ID3D12GraphicsCommandList *, UINT, ID3D12DescriptorHeap *const *) noexcept;
void root(ID3D12GraphicsCommandList *, ID3D12RootSignature *) noexcept;
void table(ID3D12GraphicsCommandList *, UINT, D3D12_GPU_DESCRIPTOR_HANDLE) noexcept;
void compute_root(ID3D12GraphicsCommandList *, ID3D12RootSignature *) noexcept;
void compute_table(ID3D12GraphicsCommandList *, UINT, D3D12_GPU_DESCRIPTOR_HANDLE) noexcept;
void unsupported(const char *) noexcept;
void recording_failure(const char *) noexcept;
void command_signature(ID3D12CommandSignature *, const D3D12_COMMAND_SIGNATURE_DESC &, bool root_arguments) noexcept;
void before_indirect(ID3D12GraphicsCommandList *, ID3D12CommandSignature *, ID3D12Resource *, ID3D12Resource *) noexcept;
void after_indirect(ID3D12GraphicsCommandList *, ID3D12CommandSignature *, UINT, ID3D12Resource *, UINT64, ID3D12Resource *, UINT64) noexcept;
void targets(ID3D12GraphicsCommandList *, UINT, const D3D12_CPU_DESCRIPTOR_HANDLE *, BOOL,
    const D3D12_CPU_DESCRIPTOR_HANDLE *) noexcept;
void barriers(ID3D12GraphicsCommandList *, UINT, const D3D12_RESOURCE_BARRIER *) noexcept;
void observe_enhanced_barriers(ID3D12GraphicsCommandList *,UINT,const D3D12_BARRIER_GROUP *) noexcept;
void diagnostic_nested_barriers(ID3D12GraphicsCommandList *, UINT, const D3D12_RESOURCE_BARRIER *) noexcept;
void seed(ID3D12GraphicsCommandList *, ID3D12Resource *, unsigned long long,
    const D3D12_RESOURCE_STATES *observed_state = nullptr) noexcept;
void resolve_seed(ID3D12GraphicsCommandList *,ID3D12Resource *,unsigned long long,D3D12_RESOURCE_STATES) noexcept;
void select_seed_branches(unsigned long long source,unsigned mask) noexcept;
bool seed_pending(unsigned long long) noexcept;
void host_seed(ID3D12GraphicsCommandList *, ID3D12Resource *native_output,
    ID3D12Resource *host_output, unsigned long long source, UINT lane, UINT side, UINT mode) noexcept;
void before_draw(ID3D12GraphicsCommandList *) noexcept;
void dispatch(ID3D12GraphicsCommandList *) noexcept;
void ray_dispatch(ID3D12GraphicsCommandList *, const D3D12_DISPATCH_RAYS_DESC *) noexcept;
void after_dispatch(ID3D12GraphicsCommandList *, UINT, UINT, UINT) noexcept;
void diagnostic_after_original(ID3D12GraphicsCommandList *) noexcept;
void after_draw(ID3D12GraphicsCommandList *, bool indexed, UINT count, UINT instances,
    UINT start, INT base, UINT first_instance) noexcept;
void clear_target(ID3D12GraphicsCommandList *, D3D12_CPU_DESCRIPTOR_HANDLE,
    const FLOAT *, UINT, const D3D12_RECT *) noexcept;
void clear_depth(ID3D12GraphicsCommandList *, D3D12_CPU_DESCRIPTOR_HANDLE, D3D12_CLEAR_FLAGS,
    FLOAT, UINT8, UINT, const D3D12_RECT *) noexcept;
void before_copy(ID3D12GraphicsCommandList *, ID3D12Resource *, ID3D12Resource *) noexcept;
void copy_texture(ID3D12GraphicsCommandList *, const D3D12_TEXTURE_COPY_LOCATION *, UINT, UINT, UINT,
    const D3D12_TEXTURE_COPY_LOCATION *, const D3D12_BOX *) noexcept;
void copy_resource(ID3D12GraphicsCommandList *, ID3D12Resource *, ID3D12Resource *) noexcept;
void copy_buffer(ID3D12GraphicsCommandList *,ID3D12Resource*,UINT64,ID3D12Resource*,UINT64,UINT64) noexcept;
void write_immediate(ID3D12GraphicsCommandList*,UINT,const D3D12_WRITEBUFFERIMMEDIATE_PARAMETER*,const D3D12_WRITEBUFFERIMMEDIATE_MODE*) noexcept;
void clear_float(ID3D12GraphicsCommandList*,D3D12_CPU_DESCRIPTOR_HANDLE,ID3D12Resource*,const FLOAT*,UINT,const D3D12_RECT*) noexcept;
void activate_source(unsigned long long) noexcept;
bool execution_active() noexcept;
void begin_commands(ID3D12GraphicsCommandList*) noexcept;
bool end_commands(ID3D12GraphicsCommandList*) noexcept;
bool dependent_resource(ID3D12Resource*) noexcept;
bool dependent_address(D3D12_GPU_VIRTUAL_ADDRESS) noexcept;
void submitted(ID3D12CommandQueue *, UINT, ID3D12CommandList *const *) noexcept;
void present(IDXGISwapChain *) noexcept;
// Optional tap for our existing native continuation routes. Keeping the tap
// empty lets standalone transport tests use those routes without product linkage.
struct route_callbacks {
    decltype(&alias) alias;
    decltype(&reset) reset;
    decltype(&heaps) heaps;
    decltype(&root) root;
    decltype(&table) table;
    decltype(&compute_root) compute_root;
    decltype(&compute_table) compute_table;
    decltype(&targets) targets;
    decltype(&barriers) barriers;
    decltype(&before_draw) before_draw;
    decltype(&after_draw) after_draw;
    decltype(&clear_target) clear_target;
    decltype(&clear_depth) clear_depth;
    decltype(&before_copy) before_copy;
    decltype(&copy_texture) copy_texture;
    decltype(&copy_resource) copy_resource;
    decltype(&unsupported) unsupported;
    decltype(&dispatch) dispatch;
    decltype(&after_dispatch) after_dispatch;
    decltype(&before_indirect) before_indirect;
    decltype(&after_indirect) after_indirect;
    decltype(&pipeline) pipeline;
    decltype(&seed_pending) seed_pending;
    decltype(&resolve_seed) resolve_seed;
    decltype(&copy_buffer) copy_buffer;
    decltype(&activate_source) activate_source;
    decltype(&execution_active) execution_active;
    decltype(&begin_commands) begin_commands;
    decltype(&end_commands) end_commands;
    decltype(&submitted) submitted;
    decltype(&copy_views) copy_views;
    decltype(&dependent_resource) dependent_resource;
    decltype(&ray_dispatch) ray_dispatch;
    decltype(&recording_failure) failure;
    decltype(&write_immediate) write_immediate;
    decltype(&clear_float) clear_float;
    decltype(&diagnostic_after_original) diagnostic_after_original=nullptr;
    decltype(&observe_enhanced_barriers) observe_enhanced_barriers=nullptr;
};
inline std::atomic<const route_callbacks *> route_observer = nullptr;
}
