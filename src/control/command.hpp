#pragma once
#include <charconv>
#include <cmath>
#include <initializer_list>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace twinmeleon::control {
class command_error : public std::runtime_error {public:using std::runtime_error::runtime_error;};
inline std::string json_string(std::string_view value) {
    constexpr char hex[]="0123456789abcdef";
    std::string result="\"";
    for(const unsigned char c:value) {
        if(c=='\"'||c=='\\'){result+='\\';result+=static_cast<char>(c);}
        else if(c<32){result+="\\u00";result+=hex[c>>4];result+=hex[c&15];}
        else result+=static_cast<char>(c);
    }
    return result+'\"';
}
struct command {
    std::string id,operation;
    std::map<std::string,std::string> arguments;
    const std::string& require(const char* key)const {
        const auto found=arguments.find(key);
        if(found==arguments.end())throw command_error(std::string("Missing control argument: ")+key);
        return found->second;
    }
    bool contains(const char* key)const{return arguments.contains(key);}
    void only(std::initializer_list<std::string_view> keys)const {
        for(const auto& [key,value]:arguments) {
            (void)value;bool known=false;
            for(const auto allowed:keys)known|=key==allowed;
            if(!known)throw command_error("Unknown control argument: "+key);
        }
    }
};
inline bool boolean(std::string_view text) {
    if(text=="1")return true;if(text=="0")return false;
    throw command_error("Control boolean must be 0 or 1");
}
inline float number(std::string_view text,float minimum,float maximum) {
    float result=0;const auto parsed=std::from_chars(text.data(),text.data()+text.size(),result);
    if(parsed.ec!=std::errc{} || parsed.ptr!=text.data()+text.size() || !std::isfinite(result) || result<minimum || result>maximum)
        throw command_error("Control number must be finite and within the setting's allowed range");
    return result;
}
inline command parse(std::string_view text) {
    command result;std::map<std::string,std::string> fields;
    if(text.starts_with("\xef\xbb\xbf"))throw command_error("Control requests require UTF-8 without BOM");
    while(!text.empty()) {
        const auto end=text.find('\n');auto line=text.substr(0,end);
        if(!line.empty() && line.back()=='\r')line.remove_suffix(1);
        if(!line.empty()) {
            const auto equals=line.find('=');
            if(equals==line.npos || !equals)throw command_error("Invalid control request field");
            if(equals>64 || line.substr(0,equals).find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=line.npos)
                throw command_error("Invalid control argument name");
            for(const unsigned char c:line)if(c<32)throw command_error("Control field contains a control character");
            if(!fields.emplace(line.substr(0,equals),line.substr(equals+1)).second)throw command_error("Duplicate control request field");
        }
        if(end==text.npos)break;text.remove_prefix(end+1);
    }
    if(!fields.contains("format") || fields.at("format")!="1")throw command_error("Unsupported control request format");
    for(const auto key:{"id","operation"})if(!fields.contains(key)||fields.at(key).empty())throw command_error(std::string("Missing control request field: ")+key);
    result.id=fields.at("id");result.operation=fields.at("operation");
    if(result.id.size()!=32 || result.id.find_first_not_of("0123456789abcdef")!=result.id.npos)throw command_error("Control request id must be a lowercase UUID without separators");
    if(result.operation.size()>64 || result.operation.find_first_not_of("abcdefghijklmnopqrstuvwxyz-")!=result.operation.npos)throw command_error("Invalid control operation name");
    fields.erase("format");fields.erase("id");fields.erase("operation");result.arguments=std::move(fields);
    return result;
}
inline std::string response(const command& request,std::string_view state,std::string_view snapshot,std::string_view detail={}) {
    return "{\"format\":1,\"id\":"+json_string(request.id)+",\"operation\":"+json_string(request.operation)+
        ",\"state\":"+json_string(state)+",\"detail\":"+json_string(detail)+",\"snapshot\":"+std::string(snapshot)+"}";
}
}
