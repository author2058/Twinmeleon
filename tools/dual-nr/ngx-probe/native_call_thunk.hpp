#pragma once
#include <windows.h>
#include <vector>
#include <cstring>
#include <stdexcept>
#include <string>

namespace twmn_native_call {
// Observe/transform integer and pointer arguments, then preserve the caller
// and original stack with a tail jump. Each entry owns its continuation.
struct Thunk {
    void* memory=nullptr;
    RUNTIME_FUNCTION unwind{};
    ~Thunk(){if(memory){if(unwind.EndAddress)RtlDeleteFunctionTable(&unwind);VirtualFree(memory,0,MEM_RELEASE);}}
    // A leaf jump reads an atomically published continuation without changing
    // arguments, the return address or the stack; it needs no unwind entry.
    void InitForward(void* target_address) {
        unsigned char code[12]={0x48,0xb8,0,0,0,0,0,0,0,0,0xff,0x20};
        std::memcpy(code+2,&target_address,sizeof(target_address));
        memory=VirtualAlloc(nullptr,4096,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
        if(!memory)throw std::runtime_error("Native entry allocation win32="+std::to_string(GetLastError()));
        std::memcpy(memory,code,sizeof(code));
        DWORD previous=0;
        if(!VirtualProtect(memory,4096,PAGE_EXECUTE_READ,&previous))throw std::runtime_error("Native entry protection win32="+std::to_string(GetLastError()));
        if(!FlushInstructionCache(GetCurrentProcess(),memory,sizeof(code)))throw std::runtime_error("Native entry instruction cache win32="+std::to_string(GetLastError()));
    }
    void Init(void* context,void* callback,void** original,bool select_target=false) {
        Build(context,callback,original,select_target,false);
    }
    // The observer calls its own continuation and returns the integer result.
    void InitResult(void* context,void* callback) {Build(context,callback,nullptr,false,true);}
private:
    void Build(void* context,void* callback,void** original,bool select_target,bool return_result) {
        std::vector<unsigned char> code={0x48,0x83,0xec,0x68,
            0x48,0x89,0x4c,0x24,0x20,0x48,0x89,0x54,0x24,0x28,
            0x4c,0x89,0x44,0x24,0x30,0x4c,0x89,0x4c,0x24,0x38,
            0x48,0x8d,0x54,0x24,0x20,0x4c,0x8d,0x84,0x24,0x90,0,0,0,0x48,0xb9};
        auto pointer=[&](void* value){const auto* bytes=reinterpret_cast<const unsigned char*>(&value);code.insert(code.end(),bytes,bytes+sizeof(value));};
        pointer(context);code.insert(code.end(),{0x48,0xb8});pointer(callback);
        code.insert(code.end(),{0xff,0xd0,
            0x48,0x8b,0x4c,0x24,0x20,0x48,0x8b,0x54,0x24,0x28,
            0x4c,0x8b,0x44,0x24,0x30,0x4c,0x8b,0x4c,0x24,0x38,
            0x48,0x83,0xc4,0x68});
        if(return_result)code.push_back(0xc3);
        else if(select_target)code.insert(code.end(),{0xff,0xe0}); // callback selects a per-call continuation
        else {code.insert(code.end(),{0x48,0xb8});pointer(original);code.insert(code.end(),{0xff,0x20});}
        memory=VirtualAlloc(nullptr,4096,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
        if(!memory)throw std::runtime_error("Driver object boundary allocation win32="+std::to_string(GetLastError()));
        std::memcpy(memory,code.data(),code.size());
        const unsigned char info[]={1,4,1,0,4,0xc2,0,0}; // UWOP_ALLOC_SMALL, 104 bytes
        std::memcpy(static_cast<unsigned char*>(memory)+128,info,sizeof(info));
        unwind={0,static_cast<DWORD>(code.size()),128};
        if(!RtlAddFunctionTable(&unwind,1,reinterpret_cast<DWORD64>(memory)))throw std::runtime_error("Driver object boundary unwind registration failed");
        DWORD previous=0;
        if(!VirtualProtect(memory,4096,PAGE_EXECUTE_READ,&previous))throw std::runtime_error("Driver object boundary protection win32="+std::to_string(GetLastError()));
        if(!FlushInstructionCache(GetCurrentProcess(),memory,code.size()))throw std::runtime_error("Driver object boundary instruction cache win32="+std::to_string(GetLastError()));
    }
};
}
