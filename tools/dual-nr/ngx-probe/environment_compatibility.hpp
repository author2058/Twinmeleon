#pragma once
#include "replay_policy.hpp"
#include <map>
#include <string>

namespace ngx_environment {
struct Compatibility {
    ngx_replay::Policy replay=ngx_replay::Policy::automatic;
    bool native_object_query=true;
    bool operator==(const Compatibility&)const=default;
    static Compatibility Parse(const std::map<std::string,std::string>& fields) {
        Compatibility result;
        if(const auto value=fields.find("ngxReplay");value!=fields.end())result.replay=ngx_replay::Parse(value->second);
        if(const auto value=fields.find("nativeObjectQuery");value!=fields.end()) {
            if(value->second!="0" && value->second!="1")throw std::runtime_error("nativeObjectQuery requires 0 or 1");
            result.native_object_query=value->second=="1";
        }
        return result;
    }
    void Store(std::map<std::string,std::string>& fields)const {
        fields["ngxReplay"]=ngx_replay::Name(replay);
        fields["nativeObjectQuery"]=native_object_query?"1":"0";
    }
};
}
