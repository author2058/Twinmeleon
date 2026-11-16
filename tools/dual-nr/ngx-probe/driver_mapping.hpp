#pragma once
#include "environment.hpp"
#include "driver_mapping_key.hpp"
#include <bcrypt.h>
#include <winver.h>
#include <limits>
#include <iostream>
#include <iomanip>

// Independent encrypted compatibility data. Names resolve through exports;
// the supported calling contract remains compiled code, never arbitrary FFI.
namespace ngx_driver {
inline constexpr std::array<unsigned char,8> magic={'T','W','M','N','M','A','P',1};
inline constexpr size_t nonce_size=12,tag_size=16,prefix_size=magic.size()+nonce_size+tag_size;
inline void CryptoCheck(NTSTATUS status,const char* operation) {
    if(status<0) throw std::runtime_error(std::string(operation)+" NTSTATUS="+std::to_string(static_cast<unsigned>(status)));
}
struct Cipher {
    BCRYPT_ALG_HANDLE algorithm=nullptr;
    BCRYPT_KEY_HANDLE key=nullptr;
    ~Cipher() { if(key) BCryptDestroyKey(key); if(algorithm) BCryptCloseAlgorithmProvider(algorithm,0); }
    void Init() {
        CryptoCheck(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_AES_ALGORITHM,nullptr,0),"Driver mapping AES provider");
        CryptoCheck(BCryptSetProperty(algorithm,BCRYPT_CHAINING_MODE,reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)),sizeof(BCRYPT_CHAIN_MODE_GCM),0),"Driver mapping GCM mode");
        CryptoCheck(BCryptGenerateSymmetricKey(algorithm,&key,nullptr,0,const_cast<PUCHAR>(mapping_key.data()),static_cast<ULONG>(mapping_key.size()),0),"Driver mapping AES key");
    }
};
inline std::vector<unsigned char> ReadBinary(const std::filesystem::path& path) {
    std::ifstream input(path,std::ios::binary|std::ios::ate);
    if(!input) throw std::runtime_error("Driver mapping cannot be opened: "+input_probe::Utf8(path.native()));
    const auto length=input.tellg();
    if(length<static_cast<std::streamoff>(prefix_size) || static_cast<unsigned long long>(length)>std::numeric_limits<ULONG>::max()) throw std::runtime_error("Invalid encrypted driver mapping length");
    std::vector<unsigned char> bytes(static_cast<size_t>(length)); input.seekg(0);
    input.read(reinterpret_cast<char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));
    if(!input) throw std::runtime_error("Driver mapping read failed");
    return bytes;
}
inline BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO Auth(std::vector<unsigned char>& bytes) {
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO auth; BCRYPT_INIT_AUTH_MODE_INFO(auth);
    auth.pbNonce=bytes.data()+magic.size(); auth.cbNonce=static_cast<ULONG>(nonce_size);
    auth.pbTag=auth.pbNonce+nonce_size; auth.cbTag=static_cast<ULONG>(tag_size);
    auth.pbAuthData=bytes.data(); auth.cbAuthData=static_cast<ULONG>(magic.size());
    return auth;
}
inline std::map<std::string,std::string> Read(const std::filesystem::path& path) {
    auto bytes=ReadBinary(path);
    if(!std::equal(magic.begin(),magic.end(),bytes.begin())) throw std::runtime_error("Unsupported encrypted driver mapping format");
    Cipher cipher; cipher.Init(); auto auth=Auth(bytes);
    std::string text(bytes.size()-prefix_size,'\0'); ULONG written=0;
    CryptoCheck(BCryptDecrypt(cipher.key,bytes.data()+prefix_size,static_cast<ULONG>(text.size()),&auth,nullptr,0,reinterpret_cast<PUCHAR>(text.data()),static_cast<ULONG>(text.size()),&written,0),"Driver mapping decrypt/authenticate");
    if(written!=text.size()) throw std::runtime_error("Driver mapping decrypted length mismatch");
    return ngx_environment::FieldsText(text,"TwinmeleonNgxDriverMap");
}
inline void Pack(const std::string& text,const std::filesystem::path& path) {
    const auto fields=ngx_environment::FieldsText(text,"TwinmeleonNgxDriverMap");
    ngx_environment::Required(fields,"revision");
    if(text.size()>std::numeric_limits<ULONG>::max()-prefix_size) throw std::runtime_error("Driver mapping exceeds CNG byte range");
    std::vector<unsigned char> bytes(prefix_size+text.size()); std::copy(magic.begin(),magic.end(),bytes.begin());
    CryptoCheck(BCryptGenRandom(nullptr,bytes.data()+magic.size(),static_cast<ULONG>(nonce_size),BCRYPT_USE_SYSTEM_PREFERRED_RNG),"Driver mapping nonce");
    Cipher cipher; cipher.Init(); auto auth=Auth(bytes); ULONG written=0;
    CryptoCheck(BCryptEncrypt(cipher.key,reinterpret_cast<PUCHAR>(const_cast<char*>(text.data())),static_cast<ULONG>(text.size()),&auth,nullptr,0,bytes.data()+prefix_size,static_cast<ULONG>(text.size()),&written,0),"Driver mapping encrypt");
    if(written!=text.size()) throw std::runtime_error("Driver mapping encrypted length mismatch");
    const auto temporary=std::filesystem::path(path.native()+L".tmp");
    std::ofstream output(temporary,std::ios::binary|std::ios::trunc);
    output.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size())); output.close();
    if(!output) throw std::runtime_error("Driver mapping write failed");
    if(!MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) throw std::runtime_error("Driver mapping replace win32="+std::to_string(GetLastError()));
}
struct Selection {
    std::filesystem::path runtime,map;
    std::string file_version,release,abi,revision;
    bool exact=false;
};
inline Selection Select(const std::filesystem::path& runtime,const std::filesystem::path& map) {
    DWORD unused=0; const auto size=GetFileVersionInfoSizeW(runtime.c_str(),&unused);
    if(!size) throw std::runtime_error("NGX driver file version unavailable win32="+std::to_string(GetLastError()));
    std::vector<unsigned char> bytes(size);
    if(!GetFileVersionInfoW(runtime.c_str(),0,size,bytes.data())) throw std::runtime_error("NGX driver version read win32="+std::to_string(GetLastError()));
    VS_FIXEDFILEINFO* info=nullptr; UINT length=0;
    if(!VerQueryValueW(bytes.data(),L"\\",reinterpret_cast<void**>(&info),&length) || length<sizeof(*info) || info->dwSignature!=0xfeef04bd) throw std::runtime_error("NGX driver fixed file version missing");
    const auto version=std::to_string(HIWORD(info->dwFileVersionMS))+"."+std::to_string(LOWORD(info->dwFileVersionMS))+"."+std::to_string(HIWORD(info->dwFileVersionLS))+"."+std::to_string(LOWORD(info->dwFileVersionLS));
    const auto fields=Read(map); const auto prefix="driver."+version+".";
    const auto found=fields.find(prefix+"abi");
    // Version records are compatibility overrides, not a launch allowlist.
    // No record uses the existing calling contract; export/call errors remain visible.
    if(found==fields.end()) return {runtime,map,version,"","ngx-core-ext-v1",ngx_environment::Required(fields,"revision"),false};
    if(found->second!="ngx-core-ext-v1") throw std::runtime_error("Unsupported NGX driver ABI family: "+found->second);
    return {runtime,map,version,ngx_environment::Required(fields,(prefix+"release").c_str()),found->second,ngx_environment::Required(fields,"revision"),true};
}
inline Selection Select(HMODULE runtime,const std::filesystem::path& map) {
    std::vector<wchar_t> path(32768); const auto size=GetModuleFileNameW(runtime,path.data(),static_cast<DWORD>(path.size()));
    if(!size || size==path.size()) throw std::runtime_error("NGX loaded module path win32="+std::to_string(GetLastError()));
    return Select(std::filesystem::path(std::wstring(path.data(),size)),map);
}
inline void Print(const Selection& entry) {
    std::cout<<"{\"event\":\"ngx_driver_mapping\",\"runtime\":"<<std::quoted(input_probe::Utf8(entry.runtime.native()))<<",\"mapping\":"<<std::quoted(input_probe::Utf8(entry.map.native()))
        <<",\"file_version\":"<<std::quoted(entry.file_version)<<",\"driver_release\":"<<std::quoted(entry.release)<<",\"abi\":"<<std::quoted(entry.abi)<<",\"revision\":"<<std::quoted(entry.revision)<<",\"selection\":\""<<(entry.exact?"exact":"default")<<"\"}"<<std::endl;
}
}
