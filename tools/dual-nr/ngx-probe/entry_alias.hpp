#pragma once
#include "package_inspection.hpp"
#include <cstring>

namespace ngx_entry {
// This is ownership of a filesystem alias, not a plugin identity or admission
// record. File IDs let an installer replace either file without Twmn deleting
// a new user-owned entry or silently continuing to load the old payload.
struct AliasIdentity { DWORD volume,index_high,index_low; bool operator==(const AliasIdentity&) const=default; };
inline AliasIdentity FileIdentity(const std::filesystem::path& path) {
    const auto file=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
    if(file==INVALID_HANDLE_VALUE)throw std::runtime_error("Native entry file identity path="+input_probe::Utf8(path.native())+" win32="+std::to_string(GetLastError()));
    BY_HANDLE_FILE_INFORMATION info{};const auto success=GetFileInformationByHandle(file,&info);const auto error=GetLastError();CloseHandle(file);
    if(!success)throw std::runtime_error("Native entry file identity win32="+std::to_string(error));
    return {info.dwVolumeSerialNumber,info.nFileIndexHigh,info.nFileIndexLow};
}
inline std::filesystem::path AliasRecord(const std::filesystem::path& entry) {return std::filesystem::path(entry.native()+L".twinmeleon-entry");}
inline std::filesystem::path OwnedAliasSource(const std::filesystem::path& entry) {
    const auto record=AliasRecord(entry);
    if(!std::filesystem::exists(record))return {};
    std::ifstream stream(record,std::ios::binary);char magic[8]{};AliasIdentity identity{};
    stream.read(magic,sizeof(magic));stream.read(reinterpret_cast<char*>(&identity),sizeof(identity));
    if(!stream || std::memcmp(magic,"TWMNAL01",8))throw std::runtime_error("Native entry ownership record is invalid: "+input_probe::Utf8(record.native()));
    const std::string source{std::istreambuf_iterator<char>(stream),std::istreambuf_iterator<char>()};
    if(stream.bad() || source.empty() || source.starts_with("\xef\xbb\xbf"))throw std::runtime_error("Native entry ownership path is invalid: "+input_probe::Utf8(record.native()));
    if(!std::filesystem::exists(entry) || FileIdentity(entry)!=identity)return {};
    const std::filesystem::path path(std::u8string_view(reinterpret_cast<const char8_t*>(source.data()),source.size()));
    if(!path.is_absolute() || path.parent_path()!=entry.parent_path())throw std::runtime_error("Native entry ownership source must stay in its package directory");
    return path;
}
inline void RecordAlias(const std::filesystem::path& entry,const std::filesystem::path& source) {
    const auto record=AliasRecord(entry),temporary=std::filesystem::path(record.native()+L".tmp");
    const auto identity=FileIdentity(entry);const auto text=input_probe::Utf8(source.native());
    std::ofstream stream(temporary,std::ios::binary|std::ios::trunc);
    stream.write("TWMNAL01",8);stream.write(reinterpret_cast<const char*>(&identity),sizeof(identity));stream.write(text.data(),static_cast<std::streamsize>(text.size()));stream.close();
    if(!stream)throw std::runtime_error("Native entry ownership record write failed: "+input_probe::Utf8(record.native()));
    if(!MoveFileExW(temporary.c_str(),record.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Native entry ownership record replace win32="+std::to_string(GetLastError()));
}
}
