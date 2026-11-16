#pragma once
#include "audience_fg_inputs.hpp"
#include <atomic>

namespace twmn_audience_fg {
inline thread_local bool observing_call=false,recording_fault=false;
inline std::string FaultAddress(std::uintptr_t address) {
    HMODULE module=nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(address),&module);
    wchar_t path[1024]{};const auto count=module?GetModuleFileNameW(module,path,1024):0;
    constexpr char hex[]="0123456789abcdef";std::string name;
    if(count && count<1024) {
        char bytes[3072]{};const auto length=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,path,count,bytes,3072,nullptr,nullptr);
        for(int i=0;i<length;++i){const auto c=static_cast<unsigned char>(bytes[i]);name+=hex[c>>4];name+=hex[c&15];}
    }
    return "{\"address\":"+std::to_string(address)+",\"module_base\":"+std::to_string(reinterpret_cast<std::uintptr_t>(module))+
        ",\"rva\":"+std::to_string(address-reinterpret_cast<std::uintptr_t>(module))+",\"module_path_hex\":\""+name+"\"}";
}
inline LONG CALLBACK RecordFault(EXCEPTION_POINTERS* error) {
    if(!observing_call || recording_fault || error->ExceptionRecord->ExceptionCode!=EXCEPTION_ACCESS_VIOLATION || !report)return EXCEPTION_CONTINUE_SEARCH;
    recording_fault=true;
    void* stack[24]{};const auto count=RtlCaptureStackBackTrace(0,24,stack,nullptr);
    std::string fields=",\"exception_code\":"+std::to_string(error->ExceptionRecord->ExceptionCode)+
        ",\"instruction\":"+FaultAddress(error->ContextRecord->Rip)+",\"stack_pointer\":"+std::to_string(error->ContextRecord->Rsp)+",\"stack\":[";
    for(USHORT i=0;i<count;++i){if(i)fields+=',';fields+=FaultAddress(reinterpret_cast<std::uintptr_t>(stack[i]));}
    fields+=']';report("audience_fg_first_chance_error",fields);
    recording_fault=false;return EXCEPTION_CONTINUE_SEARCH;
}
class FaultObservation {
    void* handler=nullptr;
public:
    FaultObservation(){handler=AddVectoredExceptionHandler(1,RecordFault);if(!handler)throw std::runtime_error("Audience FG exception diagnostic registration failed");}
    ~FaultObservation(){if(handler)RemoveVectoredExceptionHandler(handler);}
};
struct CallObservation {
    bool previous=observing_call;
    CallObservation(){observing_call=true;}
    ~CallObservation(){observing_call=previous;}
};
}
