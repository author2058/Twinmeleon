#pragma once
#include "ngx_abi.hpp"
#include <bit>
#include <string>
#include <vector>
#include <type_traits>
#include <cstdint>
namespace ngx_parameters {
enum class Kind { ull, floating, real, uint, integer, d3d11, d3d12, pointer };
enum class CaptureScope { all, source_replay };
inline bool NativePresentationParameter(const std::string& name) {
    // The shared NGX block may retain another feature's queue, allocator,
    // callbacks and capability results after a native FG evaluation.
    return name.starts_with("DLSSG.") || name.starts_with("FrameGeneration.");
}
template<class T> struct Type;
#define TWMN_TYPE(kind,type) template<> struct Type<type> { static constexpr Kind value=Kind::kind; };
TWMN_TYPE(ull,unsigned long long) TWMN_TYPE(floating,float) TWMN_TYPE(real,double) TWMN_TYPE(uint,unsigned)
TWMN_TYPE(integer,int) TWMN_TYPE(d3d11,ID3D11Resource*) TWMN_TYPE(d3d12,ID3D12Resource*) TWMN_TYPE(pointer,void*)
#undef TWMN_TYPE
inline const char* KindName(Kind kind) {
    const char* names[]={"ull","float","double","uint","int","d3d11","d3d12","void_pointer"};
    return names[static_cast<unsigned>(kind)];
}
inline std::string NameBytes(const std::string& name) {
    const char hex[]="0123456789abcdef"; std::string encoded; encoded.reserve(name.size()*2);
    for(const unsigned char byte:name) { encoded.push_back(hex[byte>>4]); encoded.push_back(hex[byte&15]); }
    return encoded;
}
template<class T> unsigned long long Bits(T value) {
    if constexpr(std::is_pointer_v<T>) return reinterpret_cast<uintptr_t>(value);
    else if constexpr(std::is_same_v<T,float>) return std::bit_cast<unsigned>(value);
    else if constexpr(std::is_same_v<T,double>) return std::bit_cast<unsigned long long>(value);
    else return static_cast<unsigned long long>(value);
}
struct Value { std::string name; Kind kind{}; unsigned long long bits=0,order=0; };
struct Snapshot {
    unsigned long long id=0,resets=0,sets=0;
    bool from_factory=false,prepopulated=false;
    std::vector<Value> values;
};
}
