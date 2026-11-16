#include <d3d12.h>
#include <atomic>
#include <map>
#include <vector>
#include <stdexcept>
#include <string>
#include <iostream>

namespace contract_test {
struct ResourceRef {ID3D12Resource* value;ID3D12Resource* Get() const{return value;}};
struct Transition {ID3D12Resource* resource;UINT part;D3D12_RESOURCE_STATES before,after;};
std::vector<Transition> transitions;
namespace d3d12_replay_resource_parts {
void transition(ID3D12GraphicsCommandList*,ID3D12Resource* resource,UINT part,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after) {
    transitions.push_back({resource,part,before,after});
}
}
struct State {
    ID3D12Resource* failed_resource=nullptr;
    struct NativeBorrow {ResourceRef resource;UINT part;D3D12_RESOURCE_STATES before,after;};
    std::vector<NativeBorrow> native_borrows;
    std::map<std::pair<ID3D12Resource*,UINT>,size_t> native_borrow_indices;
    std::map<ID3D12Resource*,std::map<UINT,D3D12_RESOURCE_STATES>> substates;
    std::map<ID3D12Resource*,D3D12_RESOURCE_STATES> states;
};
unsigned resolves=0;
bool resolve(ID3D12Resource*,UINT,D3D12_RESOURCE_STATES* value){++resolves;*value=D3D12_RESOURCE_STATE_COMMON;return true;}
using Resolver=decltype(&resolve);
std::atomic<Resolver> submitted_state_resolver{resolve};
unsigned interleaved_commands_depth=0;
bool uniform_available=true;
D3D12_RESOURCE_STATES uniform_value=D3D12_RESOURCE_STATE_COMMON;
bool uniform_resolve(ID3D12Resource*,D3D12_RESOURCE_STATES* value){*value=uniform_value;return uniform_available;}
std::atomic<decltype(&uniform_resolve)> uniform_submitted_state_resolver{uniform_resolve};
bool owns(State&,ID3D12Resource*){return false;}
#include "../src/discovery/d3d12_downstream_replay_borrow.inl"
}
int main() {
    using namespace contract_test;
    try {
        State state;
        auto* common=reinterpret_cast<ID3D12Resource*>(uintptr_t(9000000));
        D3D12_RESOURCE_DESC shape{};shape.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        shape.Width=shape.Height=4096;shape.DepthOrArraySize=2048;shape.MipLevels=13;
        if(!native_common_shader_read(state,common,shape))throw std::runtime_error("Uniform COMMON shader input lost implicit promotion");
        uniform_available=false;
        if(native_common_shader_read(state,common,shape))throw std::runtime_error("Unknown or mixed resource was treated as uniformly COMMON");
        uniform_available=true;uniform_value=D3D12_RESOURCE_STATE_COPY_DEST;
        if(native_common_shader_read(state,common,shape))throw std::runtime_error("Explicit write state bypassed transitions");
        uniform_value=D3D12_RESOURCE_STATE_COMMON;
        shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        if(native_common_shader_read(state,common,shape))throw std::runtime_error("Depth resource was promoted implicitly");
        shape.Flags=D3D12_RESOURCE_FLAG_NONE;interleaved_commands_depth=1;
        state.states[common]=D3D12_RESOURCE_STATE_COPY_DEST;
        if(native_common_shader_read(state,common,shape))throw std::runtime_error("Current tape state was ignored");
        state.states[common]=D3D12_RESOURCE_STATE_COMMON;
        if(!native_common_shader_read(state,common,shape))throw std::runtime_error("Current tape COMMON state was ignored");
        state.substates[common][1]=D3D12_RESOURCE_STATE_COPY_DEST;
        if(native_common_shader_read(state,common,shape))throw std::runtime_error("Subresource override was ignored");
        state.substates.clear();state.states.clear();interleaved_commands_depth=0;
        constexpr UINT count=65536;
        for(UINT i=0;i<count;++i)borrow(state,nullptr,reinterpret_cast<ID3D12Resource*>(uintptr_t(i+1)),i%7,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        if(state.native_borrow_indices.size()!=count || state.native_borrows.size()!=count || resolves!=count)
            throw std::runtime_error("Unique borrowed resource parts were lost");
        for(UINT i=0;i<count;++i)borrow(state,nullptr,reinterpret_cast<ID3D12Resource*>(uintptr_t(i+1)),i%7,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        if(resolves!=count || transitions.size()!=count)throw std::runtime_error("Repeated reads changed or re-resolved borrowed states");
        auto* first=reinterpret_cast<ID3D12Resource*>(uintptr_t(1));
        borrow(state,nullptr,first,0,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        borrow(state,nullptr,first,1,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        if(state.native_borrows.size()!=count+1 || native_state(state,first,0)!=D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE ||
            native_state(state,first,1)!=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE)
            throw std::runtime_error("Updated states or distinct subresources were conflated");
        const auto before_release=transitions.size();
        release_borrows(state,nullptr);
        if(!state.native_borrows.empty() || !state.native_borrow_indices.empty() || transitions.size()!=before_release+count+1)
            throw std::runtime_error("Release left a stale borrow index");
        if(transitions[before_release].resource!=first || transitions[before_release].part!=1 ||
            transitions.back().resource!=first || transitions.back().part!=0 ||
            transitions.back().before!=D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE || transitions.back().after!=D3D12_RESOURCE_STATE_COMMON)
            throw std::runtime_error("Reverse release order or the original resource state changed");
        borrow(state,nullptr,first,0,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        if(native_common_shader_read(state,first,shape))throw std::runtime_error("Active explicit borrow was ignored");
        if(state.native_borrow_indices.at({first,0})!=0)throw std::runtime_error("A new operation reused a stale vector index");
        clear_native_borrows(state);
        if(!state.native_borrow_indices.empty() || !state.native_borrows.empty())throw std::runtime_error("Session clear left borrowed state");
        std::cout<<"{\"borrowIndex\":true,\"resourceParts\":65536,\"duplicateReads\":true,\"stateUpdates\":true,\"reverseRestore\":true,\"reset\":true,\"commonWholeResourcePromotion\":true,\"mixedUnknownDepthAndExplicitStatesPreserved\":true}\n";
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
