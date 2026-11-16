#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <vector>
#include <algorithm>

namespace twinmeleon::d3d12_replay_descriptors {
using Microsoft::WRL::ComPtr;
struct Slice {ComPtr<ID3D12DescriptorHeap> heap;UINT offset=0;};
class Arena {
    struct Page {ComPtr<ID3D12DescriptorHeap> heap;D3D12_DESCRIPTOR_HEAP_TYPE type;bool shader;UINT capacity,used=0;UINT64 frame=0;};
    std::vector<Page> pages_;
public:
    // A page remains immutable for earlier GPU work. The caller supplies the
    // actual queue-fence completion, never a CPU-frame estimate.
    HRESULT Allocate(ID3D12Device* device,D3D12_DESCRIPTOR_HEAP_TYPE type,UINT count,bool shader,
        UINT64 frame,UINT64 completed,Slice& result) {
        for(auto& page:pages_) {
            if(page.type!=type || page.shader!=shader || page.capacity<count)continue;
            if(page.frame!=frame) {
                if(page.frame>completed)continue;
                page.used=0;page.frame=frame;
            }
            if(count>page.capacity-page.used)continue;
            result={page.heap,page.used};page.used+=count;return S_OK;
        }
        // Amortize native heap allocation without imposing a workload limit.
        D3D12_DESCRIPTOR_HEAP_DESC shape{};shape.Type=type;
        shape.NumDescriptors=(std::max)(count,shader?2048u:256u);
        shape.Flags=shader?D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE:D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        Page page{};const auto status=device->CreateDescriptorHeap(&shape,IID_PPV_ARGS(&page.heap));
        if(FAILED(status))return status;
        page.heap->SetName(L"Twmn.G3.DescriptorPage");page.type=type;page.shader=shader;
        page.capacity=shape.NumDescriptors;page.used=count;page.frame=frame;
        result={page.heap,0};pages_.push_back(std::move(page));return S_OK;
    }
    std::size_t size()const noexcept{return pages_.size();}
    void Clear(){pages_.clear();}
};
}
