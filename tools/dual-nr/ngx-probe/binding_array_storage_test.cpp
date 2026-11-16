#include "binding_array_storage.hpp"
#include <d3d12.h>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <new>
#include <stdexcept>

namespace {
bool count_allocations=false;
size_t allocations=0;
void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
using Action=std::function<void(ID3D12GraphicsCommandList*)>;
}
void* operator new(size_t bytes){
    if(count_allocations)++allocations;
    if(auto* value=std::malloc(bytes?bytes:1))return value;
    throw std::bad_alloc();
}
void* operator new[](size_t bytes){return ::operator new(bytes);}
void operator delete(void* value) noexcept{std::free(value);}
void operator delete[](void* value) noexcept{std::free(value);}
void operator delete(void* value,size_t) noexcept{std::free(value);}
void operator delete[](void* value,size_t) noexcept{std::free(value);}

int main(){try{
    ngx_binding_arrays::Cache cache;
    D3D12_VERTEX_BUFFER_VIEW original{1234,256,16};
    auto first=cache.Copy(1,&original);
    original.BufferLocation=999;
    for(unsigned i=0;i<2000;++i){auto extra=cache.Copy(1,&original);(void)extra;}
    Require(first.data()->BufferLocation==1234,"caller edit or block growth changed snapshot");
    auto retained=first;
    cache.Reset();
    auto later=cache.Copy(1,&original);
    Require(later.data()!=first.data() && first.data()->BufferLocation==1234,"Reset overwrote leased generation");
    first={};retained={};
    const auto* reused=later.data();later={};cache.Reset();
    auto next=cache.Copy(1,&original);
    Require(next.data()==reused,"unleased Reset failed to reuse its storage");
    Require(cache.Copy<D3D12_VERTEX_BUFFER_VIEW>(0,&original).data()==nullptr,"zero count");
    Require(cache.Copy<D3D12_VERTEX_BUFFER_VIEW>(2,nullptr).empty(),"null views");
    ngx_binding_arrays::Saved<D3D12_VERTEX_BUFFER_VIEW> after_destroy;
    {ngx_binding_arrays::Cache temporary;after_destroy=temporary.Copy(1,&original);}
    Require(after_destroy.data()->BufferLocation==999,"cache destruction invalidated snapshot");

    constexpr unsigned calls=2469,rounds=100;
    std::vector<Action> actions;actions.reserve(calls);
    auto cycle=[&](bool pooled){
        for(unsigned i=0;i<calls;++i){
            const UINT start=i%16,count=1;
            if(pooled){
                auto saved=cache.Copy(count,&original);
                actions.emplace_back([=,saved=std::move(saved)](ID3D12GraphicsCommandList* list){list->IASetVertexBuffers(start,count,saved.data());});
            }else{
                std::vector<D3D12_VERTEX_BUFFER_VIEW> saved{original};
                actions.emplace_back([=,saved=std::move(saved)](ID3D12GraphicsCommandList* list){list->IASetVertexBuffers(start,count,saved.data());});
            }
        }
        actions.clear();cache.Reset();
    };
    next={};cycle(true);
    auto measure=[&](bool pooled){
        allocations=0;count_allocations=true;
        const auto begin=std::chrono::steady_clock::now();
        for(unsigned n=0;n<rounds;++n)cycle(pooled);
        const auto elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
        count_allocations=false;return std::pair{allocations,elapsed};
    };
    const auto old=measure(false),pooled=measure(true);
    Require(pooled.first==0,"warmed generated-shape binding still allocated");
    std::cout<<"{\"bindingArrayStorage\":true,\"immutableSnapshots\":true,\"resetAndOwnerLifetime\":true,\"calls\":"<<calls*rounds
        <<",\"oldAllocations\":"<<old.first<<",\"pooledAllocations\":"<<pooled.first
        <<",\"oldMilliseconds\":"<<old.second<<",\"pooledMilliseconds\":"<<pooled.second<<"}\n";
    return 0;
}catch(const std::exception& error){count_allocations=false;std::cerr<<error.what()<<'\n';return 2;}}
