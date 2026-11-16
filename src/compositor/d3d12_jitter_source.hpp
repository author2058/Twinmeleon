#pragma once
#include "jitter_calibration.hpp"
#include "d3d12_boundary_compositor.hpp"
#include <chrono>
#include <memory>
#include <vector>

namespace twinmeleon
{
struct d3d12_jitter_command_api
{
    d3d12_boundary_command_api compute;
    void (STDMETHODCALLTYPE *copy_buffer)(ID3D12GraphicsCommandList *, ID3D12Resource *,
        UINT64, ID3D12Resource *, UINT64, UINT64) = nullptr;
    void (STDMETHODCALLTYPE *copy_resource)(ID3D12GraphicsCommandList *,
        ID3D12Resource *, ID3D12Resource *) = nullptr;
};

// DX12 executor only: the inherited controller is also used by DX11.
// Metadata/frame resources remain owned until the actual submission fence.
class d3d12_jitter_source : public jitter_calibration
{
public:
    d3d12_jitter_source() : jitter_calibration("d3d12", {2,UINT32_MAX,4,65536}) {}
    void set_preset(const std::wstring &path);
    void set_enabled(bool value);
    bool request_calibration();
    void observe_binding(ID3D12GraphicsCommandList *list, std::uint64_t frame,
        jitter_constant_binding binding, ID3D12Resource *buffer, UINT64 offset,
        const d3d12_jitter_command_api &api, UINT observed_state=UINT_MAX);
    void observe_values(ID3D12GraphicsCommandList *list, std::uint64_t frame,
        jitter_constant_binding binding, std::span<const std::byte> values,
        const d3d12_jitter_command_api &api);
    void freeze(ID3D12GraphicsCommandList *list, std::uint64_t frame,
        const d3d12_jitter_command_api &api);
    ID3D12Resource *evaluate_pair(ID3D12GraphicsCommandList *list, std::uint64_t frame,
        ID3D12Resource *a, temporal_jitter_compensation_mode mode,
        const d3d12_jitter_command_api &api);
    void finish_submission(ID3D12CommandQueue *queue, UINT count,
        ID3D12CommandList *const *lists, d3d12_boundary_compositor::queue_signal_fn signal);
    void discard_recording(ID3D12GraphicsCommandList *list);
    void poll();
    std::string diagnostics() const;
private:
    template<class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    struct cpu_cost { std::uint64_t calls=0, ns=0, maximum_ns=0; };
    struct scoped_cpu_cost
    {
        cpu_cost *target;
        std::chrono::steady_clock::time_point start;
        explicit scoped_cpu_cost(cpu_cost *value) : target(value)
        { if(target) start=std::chrono::steady_clock::now(); }
        ~scoped_cpu_cost()
        {
            if(!target) return;
            const auto elapsed=static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now()-start).count());
            ++target->calls; target->ns+=elapsed;
            if(elapsed>target->maximum_ns) target->maximum_ns=elapsed;
        }
    };
    // Finite calibration only; nested CPU times are not additive and do not
    // represent GPU execution time. No per-binding logging or image readback.
    struct calibration_cost
    {
        cpu_cost cb, roots, allocation, initialization, poll, dispatch, analysis;
        std::uint64_t buffers=0, buffer_bytes=0, snapshot_jobs=0;
        std::uint64_t cb_copies=0, cb_bytes=0, root_uploads=0;
    } cost_;
    struct completion
    {
        Ptr<ID3D12CommandQueue> queue;
        Ptr<ID3D12Fence> fence;
        UINT64 value=0;
    };
    struct frame_job
    {
        struct root_value { UINT destination; std::vector<std::byte> bytes; };
        std::uint64_t frame=0, generation=0;
        ID3D12GraphicsCommandList *binding_list=nullptr;
        bool frozen=false, sealed=false, cancelled=false, handled=false;
        bool sample=false, score=false, vector=false;
        UINT read_bytes=0;
        Ptr<ID3D12Resource> constants, image, scores, result, readback;
        Ptr<ID3D12DescriptorHeap> descriptors;
        std::vector<Ptr<ID3D12Resource>> owners;
        std::vector<ID3D12CommandList *> pending;
        std::vector<jitter_constant_binding> layout;
        std::vector<root_value> root_values;
        std::vector<completion> completions;
        std::shared_ptr<frame_job> previous;
    };
    bool initialize(ID3D12Device *device);
    bool prepare(ID3D12Device *device);
    bool make_buffer(UINT bytes, D3D12_HEAP_TYPE heap, bool uav, Ptr<ID3D12Resource> &target);
    bool upload(std::span<const std::byte> values, Ptr<ID3D12Resource> &target);
    std::shared_ptr<frame_job> job(ID3D12GraphicsCommandList *list, std::uint64_t frame,
        const d3d12_jitter_command_api &api);
    bool bind_copy(frame_job &job, jitter_constant_binding binding, UINT &destination, UINT &size);
    bool dispatch(frame_job &job, ID3D12GraphicsCommandList *list,
        ID3D12Resource *a, temporal_jitter_compensation_mode mode,
        const d3d12_jitter_command_api &api);
    static void use_list(frame_job &job, ID3D12CommandList *list);
    Ptr<ID3D12Device> device_;
    Ptr<ID3D12RootSignature> root_;
    Ptr<ID3D12PipelineState> score_pipeline_, extract_pipeline_;
    Ptr<ID3D12Resource> missing_, candidate_upload_;
    std::vector<completion> queues_;
    UINT increment_=0, scheduled_scores_=0, vector_samples_=0;
    UINT unknown_states_=0;
    std::uint64_t generation_=0, first_frame_=0;
    std::shared_ptr<frame_job> current_, previous_;
    std::vector<std::shared_ptr<frame_job>> jobs_;
    std::vector<jitter_temporal_score> aggregate_;
    std::future<std::unique_ptr<d3d12_jitter_source>> preparation_;
    // Same finite snapshot storage budget as the existing DX11 executor.
    static constexpr UINT snapshot_bytes=6*14*65536;
};
}
