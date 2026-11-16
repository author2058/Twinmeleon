#pragma once
#include <windows.h>
#include "../input-probe/host_environment.hpp"
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <optional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

// Inspect files without loading them: public exports are entry candidates,
// never evidence of which render stage a plugin actually processes.
namespace ngx_package {
struct Module {
    std::filesystem::path path;
    unsigned machine=0;
    bool dll=false;
    std::vector<std::string> exports,imports;
    bool Has(const char* name) const {return std::find(exports.begin(),exports.end(),name)!=exports.end();}
    bool ReShadeRuntime() const {return dll && Has("ReShadeRegisterAddon") && Has("ReShadeRegisterEvent");}
    bool GraphicsProvider() const {return dll && Has("CreateDXGIFactory1") && Has("D3D12CreateDevice");}
    bool NgxCallerInterface() const {return dll && Has("NVSDK_NGX_D3D12_CreateFeature") && Has("NVSDK_NGX_D3D12_EvaluateFeature");}
};
class Image {
    std::ifstream file_;
    uint64_t length_=0;
    unsigned headers_=0;
    std::vector<IMAGE_SECTION_HEADER> sections_;
    void Read(uint64_t offset,void* target,size_t count) {
        if(offset>length_ || count>length_-offset)throw std::runtime_error("PE file range exceeds the actual file");
        file_.seekg(static_cast<std::streamoff>(offset));file_.read(static_cast<char*>(target),static_cast<std::streamsize>(count));
        if(!file_)throw std::runtime_error("PE file read failed");
    }
    template<class T> T Read(uint64_t offset) {T value{};Read(offset,&value,sizeof(value));return value;}
    uint64_t Offset(unsigned rva,size_t count=1) const {
        if(rva<headers_ && count<=uint64_t(headers_)-rva && rva<=length_ && count<=length_-rva)return rva;
        for(const auto& section:sections_) {
            if(rva<section.VirtualAddress)continue;
            const auto delta=uint64_t(rva)-section.VirtualAddress;
            if(delta<section.SizeOfRawData && count<=uint64_t(section.SizeOfRawData)-delta) {
                const auto offset=uint64_t(section.PointerToRawData)+delta;
                if(offset<=length_ && count<=length_-offset)return offset;
            }
        }
        throw std::runtime_error("PE RVA has no file-backed section");
    }
    std::string String(unsigned rva) {
        std::string result;
        for(uint64_t current=rva;current<=UINT32_MAX;++current) {
            const auto value=Read<char>(Offset(static_cast<unsigned>(current)));
            if(!value)return result;
            result.push_back(value);
        }
        throw std::runtime_error("PE string is not terminated");
    }
public:
    explicit Image(const std::filesystem::path& path):file_(path,std::ios::binary) {
        if(!file_)throw std::runtime_error("Package file cannot be opened");
        file_.seekg(0,std::ios::end);const auto end=file_.tellg();
        if(end<0)throw std::runtime_error("Package file length cannot be read");
        length_=static_cast<uint64_t>(end);file_.seekg(0);
    }
    std::optional<Module> Inspect(const std::filesystem::path& path) {
        if(length_<sizeof(WORD) || Read<WORD>(0)!=IMAGE_DOS_SIGNATURE)return {};
        const auto dos=Read<IMAGE_DOS_HEADER>(0);
        if(dos.e_lfanew<0)throw std::runtime_error("PE header offset is negative");
        const auto nt=static_cast<uint64_t>(dos.e_lfanew);
        if(Read<DWORD>(nt)!=IMAGE_NT_SIGNATURE)throw std::runtime_error("PE signature is invalid");
        const auto header=Read<IMAGE_FILE_HEADER>(nt+sizeof(DWORD));
        const auto optional=nt+sizeof(DWORD)+sizeof(header);
        const auto magic=Read<WORD>(optional);
        IMAGE_DATA_DIRECTORY export_directory{},import_directory{};
        auto directories=[&](const auto& value){
            headers_=value.SizeOfHeaders;
            if(value.NumberOfRvaAndSizes>IMAGE_DIRECTORY_ENTRY_EXPORT)export_directory=value.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
            if(value.NumberOfRvaAndSizes>IMAGE_DIRECTORY_ENTRY_IMPORT)import_directory=value.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        };
        auto read_optional=[&]<class T>() {
            constexpr auto prefix=offsetof(T,DataDirectory);
            if(header.SizeOfOptionalHeader<prefix)throw std::runtime_error("PE optional header is incomplete");
            T value{};Read(optional,&value,std::min(size_t(header.SizeOfOptionalHeader),sizeof(T)));
            const auto count=std::min(value.NumberOfRvaAndSizes,DWORD(IMAGE_NUMBEROF_DIRECTORY_ENTRIES));
            if(header.SizeOfOptionalHeader<prefix+size_t(count)*sizeof(IMAGE_DATA_DIRECTORY))throw std::runtime_error("PE data directories exceed the optional header");
            directories(value);
        };
        if(magic==IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
            read_optional.operator()<IMAGE_OPTIONAL_HEADER64>();
        } else if(magic==IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
            read_optional.operator()<IMAGE_OPTIONAL_HEADER32>();
        } else throw std::runtime_error("PE optional header format is unknown");
        const auto section_offset=optional+header.SizeOfOptionalHeader;
        sections_.resize(header.NumberOfSections);Read(section_offset,sections_.data(),sections_.size()*sizeof(IMAGE_SECTION_HEADER));
        Module result{path,header.Machine,(header.Characteristics&IMAGE_FILE_DLL)!=0,{},{}};
        if(export_directory.VirtualAddress) {
            const auto table=Read<IMAGE_EXPORT_DIRECTORY>(Offset(export_directory.VirtualAddress,sizeof(IMAGE_EXPORT_DIRECTORY)));
            const auto names_offset=Offset(table.AddressOfNames,size_t(table.NumberOfNames)*sizeof(DWORD));
            for(unsigned i=0;i<table.NumberOfNames;++i)result.exports.push_back(String(Read<DWORD>(names_offset+uint64_t(i)*sizeof(DWORD))));
        }
        if(import_directory.VirtualAddress) {
            const auto offset=Offset(import_directory.VirtualAddress,import_directory.Size);
            bool terminated=false;
            for(uint64_t i=0;i+sizeof(IMAGE_IMPORT_DESCRIPTOR)<=import_directory.Size;i+=sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
                const auto entry=Read<IMAGE_IMPORT_DESCRIPTOR>(offset+i);
                if(!entry.Name) {terminated=true;break;}
                result.imports.push_back(String(entry.Name));
            }
            if(!terminated)throw std::runtime_error("PE import directory is not terminated");
        }
        std::sort(result.exports.begin(),result.exports.end());std::sort(result.imports.begin(),result.imports.end());
        return result;
    }
};
inline std::vector<Module> Inspect(const std::filesystem::path& root) {
    if(!std::filesystem::is_directory(root))throw std::runtime_error("Package directory does not exist");
    std::vector<Module> result;
    for(const auto& entry:std::filesystem::recursive_directory_iterator(root)) {
        if(!entry.is_regular_file())continue;
        try {if(auto module=Image(entry.path()).Inspect(entry.path()))result.push_back(std::move(*module));}
        catch(const std::runtime_error& error) {throw std::runtime_error(input_probe::Utf8(entry.path().native())+": "+error.what());}
    }
    std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){return a.path<b.path;});return result;
}
inline void Print(const std::filesystem::path& root,const std::vector<Module>& modules,std::ostream& output=std::cout) {
    output<<"{\"packageInspection\":true,\"pluginExecution\":false,\"processingStage\":\"not_observed\",\"root\":"<<std::quoted(input_probe::Utf8(root.native()))<<",\"modules\":[";
    for(size_t i=0;i<modules.size();++i) {
        const auto& m=modules[i];if(i)output<<',';
        output<<"{\"path\":"<<std::quoted(input_probe::Utf8(m.path.native()))<<",\"machine\":"<<m.machine<<",\"dll\":"<<(m.dll?"true":"false")<<",\"reshadeRuntime\":"<<(m.ReShadeRuntime()?"true":"false")<<",\"graphicsProvider\":"<<(m.GraphicsProvider()?"true":"false")<<",\"ngxCallerInterface\":"<<(m.NgxCallerInterface()?"true":"false")<<",\"imports\":[";
        for(size_t j=0;j<m.imports.size();++j){if(j)output<<',';output<<std::quoted(m.imports[j]);}
        output<<"],\"exports\":[";for(size_t j=0;j<m.exports.size();++j){if(j)output<<',';output<<std::quoted(m.exports[j]);}output<<"]}";
    }
    output<<"]}";
}
}
