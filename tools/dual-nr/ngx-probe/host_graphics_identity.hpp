#pragma once
#include "native_descriptor_heaps.hpp"
#include "../diagnostic_logging.hpp"
#include <wrl/client.h>
#include <filesystem>
#include <iomanip>
#include <sstream>

namespace ngx_host {
// Creation-time only: public COM identity and driver-native identity are deliberately
// separate. Record both without changing the objects seen by an add-on.
struct GraphicsIdentityLastError {
    DWORD previous=GetLastError();
    ~GraphicsIdentityLastError(){SetLastError(previous);}
};
inline std::string GraphicsImplementationModule(IUnknown* object) {
    if(!object)return {};
    const auto method=(*reinterpret_cast<void***>(object))[0];
    HMODULE module=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(method),&module))return {};
    std::wstring path(32768,L'\0');
    const auto length=GetModuleFileNameW(module,path.data(),static_cast<DWORD>(path.size()));
    if(!length || length>=path.size())return {};
    path.resize(length);const auto bytes=std::filesystem::path(path).u8string();
    return {bytes.begin(),bytes.end()};
}
inline void ReportGraphicsIdentity(ID3D12Device* facade,ID3D12Device* native,
    ID3D12GraphicsCommandList* list,ID3D12GraphicsCommandList* native_list,const char* role="host") {
    GraphicsIdentityLastError preserve_error;
    using Microsoft::WRL::ComPtr;
    auto record=[&](const char* kind,IUnknown* object,ID3D12DeviceChild* child) {
        ComPtr<IUnknown> identity,unwrapped;
        const auto identity_result=object?object->QueryInterface(IID_PPV_ARGS(&identity)):E_POINTER;
        const auto unwrap_result=object?object->QueryInterface(continuation::unwrapped_object,
            reinterpret_cast<void**>(unwrapped.GetAddressOf())):E_POINTER;
        ComPtr<ID3D12Device> owner;ComPtr<IUnknown> owner_identity;
        const auto owner_result=child?child->GetDevice(IID_PPV_ARGS(&owner)):E_NOINTERFACE;
        const auto owner_identity_result=owner?owner->QueryInterface(IID_PPV_ARGS(&owner_identity)):E_POINTER;
        std::ostringstream row;
        row<<"{\"event\":\"graphics_object_identity\",\"role\":"<<std::quoted(role)<<",\"kind\":"<<std::quoted(kind)
            <<",\"object\":"<<reinterpret_cast<uintptr_t>(object)
            <<",\"implementation_module\":"<<std::quoted(GraphicsImplementationModule(object))
            <<",\"iunknown\":"<<reinterpret_cast<uintptr_t>(identity.Get())
            <<",\"identity_hresult\":"<<static_cast<unsigned>(identity_result)
            <<",\"unwrapped\":"<<reinterpret_cast<uintptr_t>(unwrapped.Get())
            <<",\"unwrap_hresult\":"<<static_cast<unsigned>(unwrap_result)
            <<",\"owner\":"<<reinterpret_cast<uintptr_t>(owner.Get())
            <<",\"owner_hresult\":"<<static_cast<unsigned>(owner_result)
            <<",\"owner_iunknown\":"<<reinterpret_cast<uintptr_t>(owner_identity.Get())
            <<",\"owner_identity_hresult\":"<<static_cast<unsigned>(owner_identity_result)<<"}";
        twinmeleon::logging::Write(twinmeleon::logging::Level::info,row.str(),false);
    };
    record("public_device",facade,nullptr);record("native_device",native,nullptr);
    record("public_list",list,list);record("native_list",native_list,native_list);
}
inline void ReportGraphicsIdentity(ID3D12GraphicsCommandList* list,const char* role) {
    GraphicsIdentityLastError preserve_error;
    Microsoft::WRL::ComPtr<ID3D12Device> owner,native_owner;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> native;
    list->GetDevice(IID_PPV_ARGS(&owner));
    list->QueryInterface(continuation::unwrapped_object,reinterpret_cast<void**>(native.GetAddressOf()));
    if(native)native->GetDevice(IID_PPV_ARGS(&native_owner));else native_owner=owner;
    ReportGraphicsIdentity(owner.Get(),native_owner.Get(),list,native?native.Get():list,role);
}
}
