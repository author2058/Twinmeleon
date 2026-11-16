#pragma once
#include <utility>

namespace twinmeleon::d3d12_command_context_identity {
// A context borrows its recording identity. Resolve COM while the current
// caller owns a live list, never by querying old pointer keys during a scan.
template<class Map,class Pointer,class Resolve>
auto& remember(Map& contexts,Pointer list,Resolve&& resolve) {
    auto [entry,inserted]=contexts.try_emplace(list);
    if(inserted)entry->second.recording_identity=resolve(list);
    return entry->second;
}
template<class Map,class Pointer,class Resolve>
auto find(Map& contexts,Pointer list,Resolve&& resolve) {
    auto entry=contexts.find(list);
    if(entry!=contexts.end())return entry;
    const auto identity=resolve(list);
    for(auto current=contexts.begin();current!=contexts.end();++current)
        if(current->second.recording_identity==identity)return current;
    return contexts.end();
}
}
