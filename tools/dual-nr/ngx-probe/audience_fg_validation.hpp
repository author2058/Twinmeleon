#pragma once
#include "audience_fg_inputs.hpp"
#include <d3d12sdklayers.h>
#include <wrl/client.h>
#include <set>

namespace twmn_audience_fg {
inline void Phase(const char* value) {
    if(report)report("audience_fg_phase",std::string(",\"phase\":\"")+value+'"');
}
class Validation {
    Microsoft::WRL::ComPtr<ID3D12InfoQueue1> messages;
    DWORD cookie=0;
    std::mutex mutex;
    std::set<std::pair<D3D12_MESSAGE_SEVERITY,D3D12_MESSAGE_ID>> seen;
    static void CALLBACK Message(D3D12_MESSAGE_CATEGORY,D3D12_MESSAGE_SEVERITY severity,
        D3D12_MESSAGE_ID id,LPCSTR description,void* owner) {
        if(severity>D3D12_MESSAGE_SEVERITY_WARNING || !report)return;
        auto& self=*static_cast<Validation*>(owner);
        {std::scoped_lock lock(self.mutex);if(!self.seen.emplace(severity,id).second)return;}
        constexpr char digits[]="0123456789abcdef";std::string bytes;
        for(const auto* p=reinterpret_cast<const unsigned char*>(description);p&&*p;++p){bytes+=digits[*p>>4];bytes+=digits[*p&15];}
        report("audience_fg_validation_error",",\"severity\":"+std::to_string(severity)+",\"id\":"+std::to_string(id)+",\"description_hex\":\""+bytes+'"');
    }
public:
    explicit Validation(ID3D12Device* device) {
        const auto status=device->QueryInterface(IID_PPV_ARGS(&messages));
        if(status==E_NOINTERFACE){Phase("debug_layer_unavailable");return;}
        CheckFg(status,"Audience FG debug interface");
        CheckFg(messages->RegisterMessageCallback(Message,D3D12_MESSAGE_CALLBACK_IGNORE_FILTERS,this,&cookie),"Audience FG debug callback");
    }
    ~Validation(){if(messages)messages->UnregisterMessageCallback(cookie);}
};
}
