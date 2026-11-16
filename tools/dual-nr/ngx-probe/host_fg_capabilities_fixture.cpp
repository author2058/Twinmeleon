#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <intrin.h>
#define EXPORT extern "C" __declspec(dllexport) __declspec(noinline)
EXPORT unsigned slInit(const void*,std::uint64_t){return 0;}
EXPORT unsigned slIsFeatureSupported(unsigned feature,const void*){return feature==1000?0:79;}
EXPORT unsigned slGetFeatureFunction(unsigned,const char*,void*& function){function=reinterpret_cast<void*>(0x1234);return 0;}
std::uintptr_t create_caller=0,create_list=0;
unsigned create_calls=0;
EXPORT unsigned NVSDK_NGX_D3D12_GetCapabilityParameters(){return 0;}
EXPORT unsigned NVSDK_NGX_D3D12_AllocateParameters(){return 0;}
EXPORT unsigned NVSDK_NGX_D3D12_DestroyParameters(){return 0;}
EXPORT unsigned NVSDK_NGX_D3D12_CreateFeature(void* list,unsigned,void*,void** output) {
    MEMORY_BASIC_INFORMATION memory{};VirtualQuery(_ReturnAddress(),&memory,sizeof(memory));
    create_caller=reinterpret_cast<std::uintptr_t>(memory.AllocationBase);
    create_list=reinterpret_cast<std::uintptr_t>(list);++create_calls;
    *output=reinterpret_cast<void*>(0x1234);return 21;
}
EXPORT unsigned NVSDK_NGX_D3D12_GetFeatureRequirements(void*,const unsigned*,void*){return 20;}
EXPORT std::uintptr_t FixtureCreateCaller(){return create_caller;}
EXPORT std::uintptr_t FixtureCreateList(){return create_list;}
EXPORT unsigned FixtureCreateCalls(){return create_calls;}
BOOL WINAPI DllMain(HINSTANCE,DWORD,LPVOID){return TRUE;}
