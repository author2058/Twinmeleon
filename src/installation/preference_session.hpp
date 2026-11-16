#pragma once
#include "shared_preferences.hpp"

namespace twinmeleon::installation {
enum class preference_defaults { none,settings,compare_shortcuts,output_shortcuts };
inline bool saved_as_default(preference_defaults group,std::string_view section,std::string_view name) {
    const auto scope=scope_of(section,name);
    return (group==preference_defaults::settings && scope==preference_scope::settings) ||
        (group==preference_defaults::compare_shortcuts && scope==preference_scope::compare_shortcuts) ||
        (group==preference_defaults::output_shortcuts && scope==preference_scope::output_shortcuts);
}
class preference_session {
    std::map<std::string,std::string> loaded_;
public:
    template<class T,class Shared,class Local> void field(bool write,preference_defaults defaults,
        const std::string& section,const std::string& name,T& value,Shared&& shared,Local&& local) {
        const auto scope=scope_of(section,name);
        if(scope==preference_scope::unknown)throw std::invalid_argument("Undefined Twinmeleon preference: "+section+"/"+name);
        if(defaults!=preference_defaults::none) {
            if(saved_as_default(defaults,section,name))shared(true);
            return;
        }
        if(scope==preference_scope::local){local(write,section);return;}
        const bool global=scope==preference_scope::global;
        const auto id=section+"/"+name;
        if(!write) {
            // A failed default read cannot establish a valid edit baseline.
            if(!shared(false))return;
            if(!global)local(false,section+"Overrides");
            loaded_[id]=preference_text(value);
        } else {
            const auto previous=loaded_.find(id);
            const auto next=preference_text(value);
            if(previous==loaded_.end() || previous->second==next)return;
            if(global){if(!shared(true))return;}else local(true,section+"Overrides");
            previous->second=next;
        }
    }
};
}
