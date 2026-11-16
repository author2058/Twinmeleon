#pragma once
#include "native_ui_probe.hpp"
#include "native_ui_surface_observer.hpp"
#include "../../../src/diagnostics/dual_nr_cost_probe.hpp"

namespace input_probe {
// Helper-owned native UI only. UI completion and retirement are independent of NR inputs.
class NativeUiTransport {
    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<IDXGISwapChain3> chain_;
    ComPtr<ID3D12CommandAllocator> clear_allocator_, copy_allocator_;
    ComPtr<ID3D12GraphicsCommandList> clear_, copy_;
    ComPtr<ID3D12DescriptorHeap> rtv_;
    ComPtr<ID3D12Resource> output_,published_;
    HANDLE handle_ = nullptr,publication_fence_handle_=nullptr;
    ComPtr<ID3D12Fence> fence_;
    HANDLE completed_ = nullptr;
    NativeUiSurfaceObserver observer_;
    OutputSlot* slot_ = nullptr;
    OutputSlot latest_{};
    OutputSlot* published_slot_=nullptr;
    UINT64 copy_sequence_=0;
public:
    ~NativeUiTransport() { if (handle_) CloseHandle(handle_); if(publication_fence_handle_)CloseHandle(publication_fence_handle_); if (completed_) CloseHandle(completed_); }
    void PrepareObserver(ID3D12Device* device,unsigned width,unsigned height) {
        observer_.PrepareStorage(device,width,height);
    }
    void Init(ID3D12Device* device, ID3D12CommandQueue* queue, IDXGISwapChain1* chain, unsigned producer, unsigned consumer, OutputSlot& slot, unsigned generation,bool independent_publication=false,const D3D12_RESOURCE_DESC* external_desc=nullptr) {
        device_ = device; queue_ = queue;
        Check(chain->QueryInterface(IID_PPV_ARGS(&chain_)), "UI transport swapchain3");
        Check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&clear_allocator_)), "UI clear allocator");
        Check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&copy_allocator_)), "UI copy allocator");
        Check(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, clear_allocator_.Get(), nullptr, IID_PPV_ARGS(&clear_)), "UI clear list");
        Check(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, copy_allocator_.Get(), nullptr, IID_PPV_ARGS(&copy_)), "UI copy list");
        Check(clear_->Close(), "UI clear initial Close"); Check(copy_->Close(), "UI copy initial Close");
        D3D12_DESCRIPTOR_HEAP_DESC heap{}; heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV; heap.NumDescriptors = 1;
        Check(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&rtv_)), "UI RTV heap");
        ComPtr<ID3D12Resource> backbuffer;
        if(!external_desc)Check(chain_->GetBuffer(0, IID_PPV_ARGS(&backbuffer)), "UI initial backbuffer");
        auto desc = external_desc?*external_desc:backbuffer->GetDesc();
        slot_ = &slot;
        observer_.Init(device,static_cast<unsigned>(desc.Width),desc.Height);
        // The UI wire format stays RGBA8 even when the scene swapchain is HDR.
        // Scene presenters convert only the transparent UI before Capture.
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS | D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        D3D12_HEAP_PROPERTIES memory{}; memory.Type = D3D12_HEAP_TYPE_DEFAULT;
        Check(device->CreateCommittedResource(&memory, D3D12_HEAP_FLAG_SHARED, &desc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&output_)), "UI shared texture");
        if(independent_publication) {
            desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
            Check(device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_SHARED,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&published_)),"UI immutable publication texture");
            published_slot_=&slot;slot_=&latest_;
        }
        Check(device->CreateSharedHandle(published_?published_.Get():output_.Get(), nullptr, GENERIC_ALL, OutputResourceName(producer, consumer, generation, L"ui").c_str(), &handle_), "UI shared handle");
        Check(device->CreateFence(0, independent_publication?D3D12_FENCE_FLAG_SHARED:D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)), "UI completion fence");
        if(independent_publication)Check(device->CreateSharedHandle(fence_.Get(),nullptr,GENERIC_ALL,OutputResourceName(producer,consumer,generation,L"ui-fence").c_str(),&publication_fence_handle_),"UI publication shared fence");
        completed_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!completed_) throw std::runtime_error("UI completion event Create failed");
    }
    D3D12_RESOURCE_DESC Desc() const { return output_->GetDesc(); }
    ID3D12Resource* CaptureTarget() const { return output_.Get(); }
    void ReleaseRuntime() { chain_.Reset(); } // Drop our swapchain reference before HWND teardown.
    void FinishPublication(DWORD milliseconds) {
        if(!fence_ || !copy_sequence_)return;
        const auto completed=fence_->GetCompletedValue();
        if(completed==UINT64_MAX)Check(device_->GetDeviceRemovedReason(),"UI publication retirement device status");
        if(completed<copy_sequence_) {
            Check(fence_->SetEventOnCompletion(copy_sequence_,completed_),"UI publication retirement notification");
            const auto wait=WaitForSingleObject(completed_,milliseconds);
            if(wait!=WAIT_OBJECT_0)throw std::runtime_error("UI publication retirement wait="+std::to_string(wait));
        }
    }
    void Draw(unsigned sequence, DWORD(*remaining)(), POINT cursor) {
        // Capture GPU work has completed. The independent published surface
        // may still be owned by the producer; Draw never modifies that surface.
        Check(clear_allocator_->Reset(), "UI clear allocator Reset");
        Check(clear_->Reset(clear_allocator_.Get(), nullptr), "UI clear Reset");
        ComPtr<ID3D12Resource> backbuffer;
        Check(chain_->GetBuffer(chain_->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&backbuffer)), "UI current backbuffer");
        if (backbuffer->GetDesc().Format != DXGI_FORMAT_R8G8B8A8_UNORM) throw std::runtime_error("UI-only Present requires RGBA8; use scene UI Capture for other formats");
        auto barrier = Transition(backbuffer.Get(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
        clear_->ResourceBarrier(1, &barrier);
        device_->CreateRenderTargetView(backbuffer.Get(), nullptr, rtv_->GetCPUDescriptorHandleForHeapStart());
        const float transparent[4]{}; clear_->ClearRenderTargetView(rtv_->GetCPUDescriptorHandleForHeapStart(), transparent, 0, nullptr);
        barrier = Transition(backbuffer.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
        clear_->ResourceBarrier(1, &barrier); Check(clear_->Close(), "UI clear Close");
        ID3D12CommandList* clears[] = {clear_.Get()}; queue_->ExecuteCommandLists(1, clears);
        Check(chain_->Present(0, 0), "UI native Present");
        Capture(backbuffer.Get(), D3D12_RESOURCE_STATE_PRESENT, sequence, remaining, cursor);
    }
    // A scene may convert directly into CaptureTarget and record observation
    // on that same list. Other callers retain their original capture copy.
    void RecordCapture(ID3D12GraphicsCommandList* list, ID3D12Resource* image, D3D12_RESOURCE_STATES state, POINT cursor) {
        const bool direct=image==output_.Get();
        auto before=Transition(image,state,D3D12_RESOURCE_STATE_COPY_SOURCE);
        list->ResourceBarrier(1,&before);
        if(!direct) {
            auto target=Transition(output_.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST);
            list->ResourceBarrier(1,&target);list->CopyResource(output_.Get(),image);
        }
        observer_.Record(device_.Get(),list,image,cursor);
        auto after=Transition(image,D3D12_RESOURCE_STATE_COPY_SOURCE,state);
        list->ResourceBarrier(1,&after);
        if(!direct) {
            auto target=Transition(output_.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON);
            list->ResourceBarrier(1,&target);
        }
    }
    void SubmitCapture(ID3D12CommandList* list, unsigned sequence, DWORD(*remaining)()) {
        ID3D12CommandList* copies[] = {list};
        {twinmeleon::frame_timeline::Scope submission("host_ui_capture_submit",1);queue_->ExecuteCommandLists(1, copies);}
        const auto completion=published_?++copy_sequence_:sequence;
        Check(queue_->Signal(fence_.Get(), completion), "UI completion Signal");
        Check(fence_->SetEventOnCompletion(completion, completed_), "UI completion notification");
        DWORD wait=0;{ngx_cost::Scope cost(ngx_cost::ui_capture_wait);wait=WaitForSingleObject(completed_, remaining());}
        if (wait != WAIT_OBJECT_0) throw std::runtime_error("UI GPU completion wait=" + std::to_string(wait));
        Check(device_->GetDeviceRemovedReason(), "UI GPU device status");
        observer_.Publish(*slot_);
        if(twmn_diagnostics::Detailed()) twmn_diagnostics::Record(std::cerr) << "native_ui_shared sequence=" << sequence << " overlay_callbacks=" << ui_draw_callbacks << std::endl;
    }
    // Capture of an already drawn UI never issues another native Present.
    void Capture(ID3D12Resource* image, D3D12_RESOURCE_STATES state, unsigned sequence, DWORD(*remaining)(), POINT cursor) {
        FinishPublication(remaining()); // This legacy path reuses the publication allocator.
        Check(copy_allocator_->Reset(),"UI capture allocator Reset");Check(copy_->Reset(copy_allocator_.Get(),nullptr),"UI capture Reset");
        RecordCapture(copy_.Get(),image,state,cursor);Check(copy_->Close(),"UI copy Close");
        SubmitCapture(copy_.Get(),sequence,remaining);
    }
    void Publish(DWORD(*remaining)()) {
        if(!published_)throw std::logic_error("Independent native UI publication was not initialized");
        Check(copy_allocator_->Reset(),"UI publication allocator Reset");Check(copy_->Reset(copy_allocator_.Get(),nullptr),"UI publication list Reset");
        const D3D12_RESOURCE_BARRIER before[]={Transition(output_.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE),Transition(published_.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST)};
        copy_->ResourceBarrier(2,before);copy_->CopyResource(published_.Get(),output_.Get());
        const D3D12_RESOURCE_BARRIER after[]={Transition(output_.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COMMON),Transition(published_.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON)};
        copy_->ResourceBarrier(2,after);Check(copy_->Close(),"UI publication list Close");ID3D12CommandList* lists[]={copy_.Get()};
        {twinmeleon::frame_timeline::Scope submission("host_ui_publish_submit",1);queue_->ExecuteCommandLists(1,lists);}
        // The consumer imports this fence and protects its own GPU read. Its
        // consumed acknowledgement still owns reuse of the immutable surface.
        (void)remaining;
        const auto completion=++copy_sequence_;Check(queue_->Signal(fence_.Get(),completion),"UI publication completion Signal");
        published_slot_->ui_publication_fence_value=completion;
        auto& slot=*published_slot_;slot.ui_alpha_samples=latest_.ui_alpha_samples;slot.ui_cursor_covered=latest_.ui_cursor_covered;slot.ui_menu_candidates=latest_.ui_menu_candidates;
        slot.ui_sample_bounds=latest_.ui_sample_bounds;slot.ui_menu_bounds=latest_.ui_menu_bounds;slot.ui_badge_anchor=latest_.ui_badge_anchor;InterlockedExchange(&slot.ui_open,latest_.ui_open);
    }
};
}
