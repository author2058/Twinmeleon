#pragma once
#include <windows.h>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>

extern "C" IMAGE_DOS_HEADER __ImageBase;
namespace twinmeleon::build_identity {
// Metadata is a small JSON object. Return only a top-level value, so nested
// component fields cannot impersonate the package or binary identity.
inline std::optional<std::string_view> field(std::string_view json,std::string_view name) {
    size_t at=0;
    const auto whitespace=[&]{while(at<json.size()&&(json[at]==' '||json[at]=='\r'||json[at]=='\n'||json[at]=='\t'))++at;};
    const auto quoted=[&]() -> std::optional<std::string_view> {
        if(at>=json.size()||json[at++]!='"')return {};
        const auto begin=at;
        while(at<json.size()){
            if(json[at]=='\\'){at+=2;continue;}
            if(json[at]=='"'){const auto text=json.substr(begin,at-begin);++at;return text;}
            ++at;
        }
        return {};
    };
    whitespace();if(at>=json.size()||json[at++]!='{')return {};
    while(at<json.size()){
        whitespace();if(at>=json.size()||json[at]=='}')return {};
        const auto key=quoted();if(!key)return {};
        whitespace();if(at>=json.size()||json[at++]!=':')return {};
        whitespace();const auto begin=at;
        if(at>=json.size())return {};
        if(json[at]=='"'){if(!quoted())return {};}
        else if(json[at]=='{'||json[at]=='['){
            unsigned depth=0;
            do{
                if(json[at]=='"'){if(!quoted())return {};continue;}
                if(json[at]=='{'||json[at]=='[')++depth;
                if(json[at]=='}'||json[at]==']')--depth;
                ++at;
            }while(at<json.size()&&depth);
            if(depth)return {};
        }else{while(at<json.size()&&json[at]!=','&&json[at]!='}')++at;}
        auto value=json.substr(begin,at-begin);
        while(!value.empty()&&(value.back()==' '||value.back()=='\r'||value.back()=='\n'||value.back()=='\t'))value.remove_suffix(1);
        if(*key==name)return value;
        whitespace();if(at>=json.size()||json[at++]!=',')return {};
    }
    return {};
}
inline std::optional<std::string_view> text(std::string_view json,std::string_view name) {
    const auto value=field(json,name);
    if(!value||value->size()<2||value->front()!='"'||value->back()!='"')return {};
    const auto result=value->substr(1,value->size()-2);
    if(result.find_first_of("\\\"\r\n")!=std::string_view::npos)return {};
    return result;
}
inline std::optional<unsigned long long> number(std::string_view json,std::string_view name) {
    const auto value=field(json,name);if(!value||value->empty())return {};
    unsigned long long result=0;
    const auto parsed=std::from_chars(value->data(),value->data()+value->size(),result);
    if(parsed.ec!=std::errc{}||parsed.ptr!=value->data()+value->size())return {};
    return result;
}
inline bool base_version(std::string_view value) {
    unsigned dots=0,digits=0;
    for(const auto c:value){if(c=='.'){if(!digits)return false;++dots;digits=0;}else if(c>='0'&&c<='9')++digits;else return false;}
    return dots==2&&digits!=0;
}
struct identity {
    std::string version,commit;
    unsigned long long build=0;
    bool dirty=false;
    std::string label() const{return version+"-build"+std::to_string(build)+(dirty?"-dirty":"");}
    std::string log_fields() const{return "\"version\":\""+version+"\",\"build\":"+std::to_string(build)+",\"commit\":\""+commit+"\",\"dirty\":"+(dirty?"true":"false");}
};
inline std::optional<identity> parse(std::string_view json) {
    const auto version=text(json,"version"),commit=text(json,"commit");
    const auto build=number(json,"build"),format=number(json,"format");
    const auto dirty=field(json,"dirty");
    if(!version||!base_version(*version)||!commit||commit->size()!=40||!build||*build<1001||!format||*format!=1||!dirty||(*dirty!="true"&&*dirty!="false"))return {};
    for(const auto c:*commit)if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return {};
    return identity{std::string(*version),std::string(*commit),*build,*dirty=="true"};
}
inline std::optional<identity> read(HMODULE module) {
    const auto entry=FindResourceW(module,MAKEINTRESOURCEW(65001),MAKEINTRESOURCEW(10));
    if(!entry)return {};
    const auto bytes=SizeofResource(module,entry);const auto data=LockResource(LoadResource(module,entry));
    if(!data||!bytes)return {};
    return parse({static_cast<const char*>(data),bytes});
}
inline const std::optional<identity>& own() {
    static const auto value=read(reinterpret_cast<HMODULE>(&__ImageBase));return value;
}
inline std::optional<identity> read_file(const std::filesystem::path& path) {
    const auto module=LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_AS_DATAFILE|LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if(!module)return {};
    const auto result=read(module);FreeLibrary(module);return result;
}
inline bool release_name(std::string_view value) {
    if(value.empty()||value=="final")return true;
    if(!value.starts_with("beta")||value.size()==4||value[4]=='0')return false;
    for(const auto c:value.substr(4))if(c<'0'||c>'9')return false;
    return true;
}
inline std::string select_label(const identity& actual,const std::optional<identity>& host,std::string_view manifest) {
    const auto format=number(manifest,"format"),build=number(manifest,"build");
    const auto version=text(manifest,"version"),release=text(manifest,"release"),components=field(manifest,"componentBuilds"),dirty=field(manifest,"dirty");
    if(!format||*format!=2||!build||*build<1001||!version||!base_version(*version)||!release||!release_name(*release)||!components||!dirty||(*dirty!="true"&&*dirty!="false"))return actual.label();
    const auto addon_build=number(*components,"addon"),host_build=number(*components,"host");
    if(!addon_build||*addon_build!=actual.build||!host||!host_build||*host_build!=host->build)return actual.label();
    if(!release->empty()){
        if(actual.dirty||host->dirty||*dirty=="true")return actual.label();
        return std::string(*version)+"-"+std::string(*release);
    }
    return std::string(*version)+"-build"+std::to_string(*build)+(*dirty=="true"?"-dirty":"");
}
inline std::string version_text(const std::filesystem::path& runtime) {
    const auto& actual=own();if(!actual)return "Version unavailable";
    auto root=runtime;
    std::wstring module_path(32768,L'\0');
    const auto length=GetModuleFileNameW(reinterpret_cast<HMODULE>(&__ImageBase),module_path.data(),static_cast<DWORD>(module_path.size()));
    if(length&&length<module_path.size()){
        module_path.resize(length);const auto directory=std::filesystem::path(module_path).parent_path();
        if(directory.filename()==L"addons")root=directory.parent_path();
    }
    const auto manifest=root/L"package.json";
    std::error_code error;
    if(!std::filesystem::exists(manifest,error))return actual->label();
    std::ifstream stream(manifest,std::ios::binary);
    if(!stream)return actual->label();
    const std::string contents(std::istreambuf_iterator<char>(stream),{});
    return select_label(*actual,read_file(root/L"ngx-probe/Twinmeleon.NgxHost.exe"),contents);
}
}
