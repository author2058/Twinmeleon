#pragma once
#include <cstddef>
#include <cstdint>
#include <d3d12.h>

struct ID3D11Resource;
struct ID3D11DeviceContext;

// Twinmeleon-owned declarations for the Windows x64 interface we actually call.
// Export names remain external protocol identifiers. No SDK implementation,
// helper routines, import library or generated SDK header is included.
namespace ngx_abi {
using Result=std::uint32_t;
using Feature=std::uint32_t;
using Version=std::uint32_t;
inline constexpr Result success=1,invalid_parameter=0xbad00005;
inline constexpr Feature super_sampling=1,frame_generation=11;
inline constexpr Version version=0x15;
inline constexpr bool Failed(Result value) { return value>>20==0xbad; }
inline constexpr bool Succeeded(Result value) { return !Failed(value); }
struct Handle; // Provider owns this object; we only preserve its identity.

class Parameters {
public:
#define TWMN_ABI_VALUES(M) M(unsigned long long) M(float) M(double) M(unsigned int) M(int) M(ID3D11Resource*) M(ID3D12Resource*) M(void*)
#define TWMN_ABI_WRITE(T) virtual void Set(const char* name,T value)=0;
    TWMN_ABI_VALUES(TWMN_ABI_WRITE)
#undef TWMN_ABI_WRITE
#define TWMN_ABI_READ(T) virtual Result Get(const char* name,T* value) const=0;
    TWMN_ABI_VALUES(TWMN_ABI_READ)
#undef TWMN_ABI_READ
#undef TWMN_ABI_VALUES
    virtual void Reset()=0;
    // No virtual destructor: the provider's factory/destroy exports own lifetime.
};
using Progress=void(__cdecl*)(float,bool&);
using Log=void(__cdecl*)(const char*,std::uint32_t,Feature);
struct SearchPaths { const wchar_t* const* values=nullptr; std::uint32_t count=0; };
struct Logging { Log callback=nullptr; std::uint32_t level=0; bool callback_only=false; };
struct Common { SearchPaths paths; void* internal=nullptr; Logging logging; };

using ParameterFactory=Result(__cdecl*)(Parameters**);
using DestroyParameters=Result(__cdecl*)(Parameters*);
using CreateFeature=Result(__cdecl*)(ID3D12GraphicsCommandList*,Feature,Parameters*,Handle**);
using EvaluateFeature=Result(__cdecl*)(ID3D12GraphicsCommandList*,const Handle*,Parameters*,Progress);
// The recording object differs; parameter and feature ownership are shared.
using CreateFeature11=Result(__cdecl*)(ID3D11DeviceContext*,Feature,Parameters*,Handle**);
using EvaluateFeature11=Result(__cdecl*)(ID3D11DeviceContext*,const Handle*,Parameters*,Progress);
using ReleaseFeature=Result(__cdecl*)(Handle*);
using ScratchSize=Result(__cdecl*)(Feature,const Parameters*,std::size_t*);
using InitProject=Result(__cdecl*)(const char*,std::uint32_t,const char*,const wchar_t*,ID3D12Device*,const Common*,Version);
using Shutdown=Result(__cdecl*)(ID3D12Device*);
using DriverInit=Result(__cdecl*)(unsigned long long,const wchar_t*,ID3D12Device*,Version,const Common*);
using DriverShutdown=Result(__cdecl*)(ID3D12Device*,unsigned int*);

static_assert(sizeof(void*)==8 && sizeof(Result)==4 && sizeof(Parameters)==8);
static_assert(sizeof(SearchPaths)==16 && sizeof(Logging)==16 && sizeof(Common)==40);
static_assert(offsetof(Common,internal)==16 && offsetof(Common,logging)==24);
}
