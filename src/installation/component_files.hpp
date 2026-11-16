#pragma once
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace twinmeleon::installation {
inline bool same_component(const std::filesystem::path& source,const std::filesystem::path& image) {
    if(!std::filesystem::is_regular_file(image) || std::filesystem::file_size(source)!=std::filesystem::file_size(image))return false;
    std::ifstream current(source,std::ios::binary),installed(image,std::ios::binary);
    if(!current || !installed)throw std::runtime_error("Twinmeleon component could not be read");
    current.exceptions(std::ios::badbit);installed.exceptions(std::ios::badbit);
    std::array<char,16384> a{},b{};
    do {
        current.read(a.data(),a.size());installed.read(b.data(),b.size());
        if(current.gcount()!=installed.gcount() || !std::equal(a.begin(),a.begin()+current.gcount(),b.begin()))return false;
    } while(current.gcount());
    return true;
}
}
