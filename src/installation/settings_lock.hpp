#pragma once
#include "product_paths.hpp"

namespace twinmeleon::installation {
// Shared with the installer. Only settings reads/commits hold this mutex, never user interaction.
inline constexpr wchar_t settings_mutex_name[]=L"Local\\Twinmeleon.Settings";
class settings_lock {
    HANDLE mutex_=nullptr;
public:
    settings_lock() {
        mutex_=CreateMutexW(nullptr,FALSE,settings_mutex_name);
        if(!mutex_)throw std::runtime_error("Cannot create settings mutex, win32="+std::to_string(GetLastError()));
        const auto result=WaitForSingleObject(mutex_,INFINITE);
        // Abandonment grants ownership; atomic replacement keeps the last complete file readable.
        if(result!=WAIT_OBJECT_0 && result!=WAIT_ABANDONED) {
            const auto error=GetLastError();CloseHandle(mutex_);mutex_=nullptr;
            throw std::runtime_error("Cannot acquire settings mutex, win32="+std::to_string(error));
        }
    }
    ~settings_lock(){ReleaseMutex(mutex_);CloseHandle(mutex_);}
    settings_lock(const settings_lock&)=delete;
    settings_lock& operator=(const settings_lock&)=delete;
};
}
