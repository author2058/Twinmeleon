#pragma once
#include <d3d12.h>
#include <atomic>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <sstream>
#include "d3d12_replay_operation_names.hpp"

namespace twinmeleon::downstream_replay::failure_context {
// A failed recording is never complete enough to replace native commands.
// Keep this separate from enablement: already-submitted leases and seed copies
// must still retire, and toggling output must not resume an incomplete tape.
inline std::atomic<bool> stopped=false;
inline std::array<std::atomic<unsigned long long>,4> capture_descriptor_created{},capture_descriptor_live{};
inline std::array<std::atomic<unsigned long long>,4> capture_pool_created{},capture_pool_live{};
inline std::atomic<unsigned long long> capture_native_resets=0,capture_recording_resets=0;
struct Context {
    const char* stage="replay";
    unsigned kind=0;
    uintptr_t list=0,queue=0;
    unsigned descriptor_type=UINT_MAX,descriptor_count=0;
    SIZE_T descriptor=0;
};
inline thread_local Context current;
struct Scope {
    Context previous=current;
    Scope(const char* stage,unsigned kind,ID3D12GraphicsCommandList* list,ID3D12CommandQueue* queue=nullptr) noexcept {
        current={stage,kind,reinterpret_cast<uintptr_t>(list),reinterpret_cast<uintptr_t>(queue)};
    }
    ~Scope(){current=previous;}
};
inline std::string Quote(std::string_view value) {
    constexpr char hex[]="0123456789abcdef";
    std::string text="\"";
    for(unsigned char c:value) {
        if(c=='"' || c=='\\'){text+='\\';text+=static_cast<char>(c);}
        else if(c<32){text+="\\u00";text+=hex[c>>4];text+=hex[c&15];}
        else text+=static_cast<char>(c);
    }
    text+='"';return text;
}
inline std::string Fields() {
    std::ostringstream out;
    out<<",\"stage\":"<<Quote(current.stage)<<",\"kind\":"<<current.kind
       <<",\"api\":"<<Quote(operation_trace::name(current.kind))
       <<",\"command_list\":"<<current.list<<",\"queue\":"<<current.queue
       <<",\"thread\":"<<GetCurrentThreadId();
    if(current.descriptor_type!=UINT_MAX)out<<",\"descriptor_type\":"<<current.descriptor_type
       <<",\"descriptor_count\":"<<current.descriptor_count<<",\"descriptor\":"<<current.descriptor;
    return out.str();
}
}
