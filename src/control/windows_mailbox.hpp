#pragma once
#include <Windows.h>
#include "command.hpp"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>

namespace twinmeleon::control {
// One serialized local request/reply. These are wire capacities, never limits
// on game resources, plugin processing, or asynchronous initialization time.
inline constexpr size_t message_capacity=65536;
struct mailbox_wire {
    uint32_t version,pid;
    uint64_t creation;
    uint32_t request_bytes,response_bytes;
    char request[message_capacity],response[message_capacity];
};
static_assert(offsetof(mailbox_wire,request)==24 && offsetof(mailbox_wire,response)==24+message_capacity);
inline std::wstring mailbox_prefix(DWORD pid){return L"Local\\Twinmeleon.Control."+std::to_wstring(pid);}
class windows_mailbox {
    HANDLE mapping_=nullptr,request_=nullptr,response_=nullptr;
    mailbox_wire* wire_=nullptr;
    void check(bool valid,const char* operation)const {
        if(!valid)throw command_error(std::string(operation)+" win32="+std::to_string(GetLastError()));
    }
public:
    windows_mailbox()=default;
    windows_mailbox(const windows_mailbox&)=delete;
    windows_mailbox& operator=(const windows_mailbox&)=delete;
    ~windows_mailbox(){if(wire_)UnmapViewOfFile(wire_);for(auto handle:{mapping_,request_,response_})if(handle)CloseHandle(handle);}
    void open() {
        const auto pid=GetCurrentProcessId();const auto prefix=mailbox_prefix(pid);
        FILETIME created{},exited{},kernel{},user{};
        check(GetProcessTimes(GetCurrentProcess(),&created,&exited,&kernel,&user)!=FALSE,"Read control process identity");
        const auto creation=(static_cast<uint64_t>(created.dwHighDateTime)<<32)|created.dwLowDateTime;
        mapping_=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,static_cast<DWORD>(sizeof(mailbox_wire)),(prefix+L".Mailbox").c_str());
        check(mapping_!=nullptr,"Create control mailbox");
        wire_=static_cast<mailbox_wire*>(MapViewOfFile(mapping_,FILE_MAP_ALL_ACCESS,0,0,sizeof(mailbox_wire)));
        check(wire_!=nullptr,"Map control mailbox");
        if(wire_->version && (wire_->version!=1 || wire_->pid!=pid || wire_->creation!=creation))throw command_error("Control mailbox identity does not match this game instance");
        wire_->version=1;wire_->pid=pid;wire_->creation=creation;wire_->request_bytes=wire_->response_bytes=0;
        request_=CreateEventW(nullptr,FALSE,FALSE,(prefix+L".Request").c_str());check(request_!=nullptr,"Create control request event");
        response_=CreateEventW(nullptr,FALSE,FALSE,(prefix+L".Response").c_str());check(response_!=nullptr,"Create control response event");
    }
    bool available()const noexcept{return response_!=nullptr;}
    void defer()const {check(SetEvent(request_)!=FALSE,"Route control request to the game runtime");}
    std::optional<std::string> receive()const {
        if(!request_)return {};
        const auto state=WaitForSingleObject(request_,0);
        if(state==WAIT_TIMEOUT)return {};
        check(state==WAIT_OBJECT_0,"Read control request event");
        MemoryBarrier();const auto size=wire_->request_bytes;
        if(!size || size>message_capacity)throw command_error("Control request exceeds mailbox capacity or is empty");
        if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,wire_->request,static_cast<int>(size),nullptr,0))throw command_error("Control request is not valid UTF-8");
        return std::string(wire_->request,size);
    }
    void send(std::string_view value)const {
        if(value.size()>message_capacity)throw command_error("Control response exceeds mailbox capacity");
        std::memcpy(wire_->response,value.data(),value.size());wire_->response_bytes=static_cast<uint32_t>(value.size());
        MemoryBarrier();check(SetEvent(response_)!=FALSE,"Publish control response");
    }
};
}
