#include "../third_party/reshade/source/ini_file.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>

std::filesystem::path g_reshade_base_path;
void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
void Check(const std::filesystem::path& root,bool canonical_base,bool local_first) {
    std::filesystem::create_directories(root/"spelling");
    const auto physical=root/"ReShade.ini";
    // ASCII bytes are UTF-8 without BOM, as in the managed configuration.
    {std::ofstream file(physical,std::ios::binary);file<<"[INPUT]\nKeyOverlay=36,0,0,0\n";}
    reshade::ini_file::clear_cache();
    const auto raw=root/"spelling"/"..";
    const auto base=canonical_base?std::filesystem::canonical(raw):raw;
    const auto global_path=base/"ReShade.ini";
    const auto runtime_path=std::filesystem::canonical(global_path);
    auto& global=reshade::ini_file::load_cache(global_path);
    auto& local=reshade::ini_file::load_cache(runtime_path);
    Require((&global==&local)==canonical_base,"Unexpected ReShade cache identity");
    global.set("TwinmeleonUI","SelectedPage",3U);
    const unsigned binding[]{118,0,0,1};local.set("INPUT","KeyOverlay",binding);
    Require(reshade::ini_file::flush_cache(local_first?runtime_path:global_path),"First config flush failed");
    Require(reshade::ini_file::flush_cache(local_first?global_path:runtime_path),"Second config flush failed");
    reshade::ini_file disk(physical);std::vector<unsigned> actual;
    Require(disk.get("INPUT","KeyOverlay",actual),"No saved shortcut");
    const std::vector<unsigned> expected=(!canonical_base && local_first)?std::vector<unsigned>{36,0,0,0}:std::vector<unsigned>{118,0,0,1};
    Require(actual==expected,"Shortcut did not match the expected cache write order");
    std::cout<<"canonical_base="<<canonical_base<<" local_first="<<local_first<<" caches="<<(&global==&local?1:2)<<" saved_vk="<<actual[0]<<'\n';
}
int wmain(int argc,wchar_t** argv) {
    try {
        if(argc!=2)throw std::runtime_error("Expected fixture directory");
        const auto root=std::filesystem::absolute(argv[1]);
        for(bool canonical:{false,true})for(bool local_first:{true,false})Check(root,canonical,local_first);
        reshade::ini_file::clear_cache();return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
