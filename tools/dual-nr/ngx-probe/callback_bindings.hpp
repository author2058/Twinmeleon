#pragma once
#include <string_view>
#include <limits>
namespace ngx_parameters {
inline constexpr unsigned long long callback_base=std::numeric_limits<unsigned long long>::max()-4;
enum class LocalCallback : unsigned { none,resource12,buffer11,texture11,release };
inline LocalCallback Callback(std::string_view name) {
    if(name=="ResourceAllocCallback" || name=="#1")return LocalCallback::resource12;
    if(name=="BufferAllocCallback" || name=="#2")return LocalCallback::buffer11;
    if(name=="Tex2DAllocCallback" || name=="#3")return LocalCallback::texture11;
    if(name=="ResourceReleaseCallback" || name=="#4")return LocalCallback::release;
    return LocalCallback::none;
}
inline unsigned long long CallbackBinding(LocalCallback value) {return value==LocalCallback::none?0:callback_base+static_cast<unsigned>(value)-1;}
inline bool IsCallbackBinding(unsigned long long value) {return value>=callback_base && value<callback_base+4;}
using CallbackResolver=void*(*)(LocalCallback);
}
