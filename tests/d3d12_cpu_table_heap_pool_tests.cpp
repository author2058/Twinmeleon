#include "../src/discovery/d3d12_cpu_table_heap_pool.hpp"
#include <dxgi1_6.h>
#include <cstdio>
#include <stdexcept>
#include <thread>
#pragma comment(lib,"d3d12.lib")
#pragma comment(lib,"dxgi.lib")
using Microsoft::WRL::ComPtr;
static void check(HRESULT result,const char* text){if(FAILED(result))throw std::runtime_error(text);}
static void require(bool value,const char* text){if(!value)throw std::runtime_error(text);}
int main() {
    try {
        ComPtr<IDXGIFactory4> factory;check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)),"factory");
        ComPtr<IDXGIAdapter> adapter;check(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)),"WARP");
        ComPtr<ID3D12Device> device;check(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)),"device");
        auto pool=std::make_shared<twinmeleon::cpu_table_heaps::Pool>(device.Get());
        auto first=pool->acquire(17,check);const auto original=first->heap.Get();
        auto retained=first;first.reset();
        auto second=pool->acquire(17,check);
        require(second->heap.Get()!=original,"An outstanding snapshot's heap was reused");
        std::thread retire([held=std::move(retained)]() mutable {held.reset();});retire.join();
        auto third=pool->acquire(17,check);
        require(third->heap.Get()==original,"A retired heap was not reused");
        require(third->heap->GetDesc().NumDescriptors==17,"The reused table extent changed");
        auto other=pool->acquire(29,check);
        require(other->heap.Get()!=original && other->heap->GetDesc().NumDescriptors==29,"Different extents shared a heap");
        std::weak_ptr<twinmeleon::cpu_table_heaps::Pool> lifetime=pool;
        pool.reset();require(!lifetime.expired(),"Outstanding leases lost their pool/device");
        second.reset();third.reset();other.reset();
        require(lifetime.expired(),"Retired leases pinned the pool/device");
        std::puts("CPU table heap leases: retained snapshot, retired reuse, exact extent and owner retirement passed");
    }catch(const std::exception& error){std::fprintf(stderr,"%s\n",error.what());return 1;}
}
