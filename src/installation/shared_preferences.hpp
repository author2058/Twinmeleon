#pragma once
#include "product_paths.hpp"
#include "settings_lock.hpp"
#include "preference_fields.hpp"
#include <charconv>
#include <cmath>
#include <limits>
#include <type_traits>

namespace twinmeleon::installation {
template<class T> std::string preference_text(const T& value) {
    std::string text;
    if constexpr(std::is_same_v<T,std::string>)text=value;
    else if constexpr(std::is_same_v<T,bool>)text=value?"1":"0";
    else {char buffer[64];const auto result=std::to_chars(buffer,buffer+sizeof(buffer),value);if(result.ec!=std::errc{})throw std::runtime_error("Cannot format preference");text.assign(buffer,result.ptr);}
    if(text.find_first_of("\r\n")!=std::string::npos)throw std::runtime_error("Preference contains a line break");
    return text;
}
template<class T> void read_preference_text(const std::string& name,const std::string& text,T& value) {
    if constexpr(std::is_same_v<T,std::string>)value=text;
    else if constexpr(std::is_same_v<T,bool>) {if(text!="0"&&text!="1")throw std::runtime_error("Invalid shared boolean: "+name);value=text=="1";}
    else {
        T parsed{};const auto result=std::from_chars(text.data(),text.data()+text.size(),parsed);
        if(result.ec!=std::errc{}||result.ptr!=text.data()+text.size())throw std::runtime_error("Invalid shared number: "+name);
        if constexpr(std::is_floating_point_v<T>)if(!std::isfinite(parsed))throw std::runtime_error("Non-finite shared preference: "+name);
        value=parsed;
    }
}
class preferences {
    fs::path path_;
    ini data_,changes_;
public:
    preferences():preferences(current().settings){}
    explicit preferences(const fs::path& path):path_(path){if(!path_.empty()){settings_lock lock;data_=ini::read(path_);}}
    template<class T> void field(bool write,const std::string& section,const std::string& name,T& value) {
        if(path_.empty()||!shared_preference(section,name))return;
        // ReShade's shared INI keeps namespaced sections; our own Settings.ini
        // uses short names. This is a storage boundary, not legacy migration.
        const std::string own_section=section=="TwinmeleonUI"?"UI":"Labels";
        if(write) {
            auto next=preference_text(value);
            if(data_.get(own_section,name)!=next){data_.sections[own_section][name]=next;changes_.sections[own_section][name]=std::move(next);}
            return;
        }
        const auto text=data_.get(own_section,name);if(text.empty())return;
        read_preference_text(name,text,value);
    }
    void workspace(const fs::path& directory) {
        if(path_.empty())return;
        const auto value=utf8(directory.native());
        if(data_.get("General","workspace")!=value){data_.sections["General"]["workspace"]=value;changes_.sections["General"]["workspace"]=value;}
    }
    void save() {
        if(changes_.sections.empty())return;
        settings_lock lock;
        auto latest=ini::read(path_);
        for(const auto& [section,fields]:changes_.sections)
            for(const auto& [name,value]:fields)latest.sections[section][name]=value;
        latest.save(path_);
        data_=std::move(latest);changes_.sections.clear();
    }
};
}
