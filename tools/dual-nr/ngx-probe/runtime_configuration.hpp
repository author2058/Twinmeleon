#pragma once
#include "environment.hpp"

namespace ngx_entry {
inline std::string PackagePaths(const std::string& value,const std::filesystem::path& package) {
    std::istringstream items(value);std::string item,result;
    while(std::getline(items,item,',')) {
        if(!result.empty())result+=',';
        if(!item.empty())result+=input_probe::Utf8(ngx_environment::Resolve(package,item).native());
    }
    return result;
}
// One writable ReShade root per lane. Seed installed settings only once;
// subsequent starts use the lane's own config, including its saved preset.
inline bool PrepareConfiguration(const std::filesystem::path& state,const std::filesystem::path& package) {
    const auto target=state/L"ReShade.ini";if(std::filesystem::is_regular_file(target))return false;
    const auto source=package/L"ReShade.ini";std::string text;
    if(!package.empty() && std::filesystem::is_regular_file(source)) {
        if(!twinmeleon::read_preset_text(source.c_str(),text))throw std::runtime_error("Installed ReShade config cannot be read: "+input_probe::Utf8(source.native()));
        std::istringstream lines(text);std::ostringstream output;std::string line,section;
        while(std::getline(lines,line)) {
            if(!line.empty() && line.back()=='\r')line.pop_back();
            if(line.starts_with('['))section=line;
            const auto equals=line.find('=');
            if(equals!=std::string::npos) {
                const auto key=line.substr(0,equals),value=line.substr(equals+1);
                if((section=="[GENERAL]" && (key=="EffectSearchPaths" || key=="TextureSearchPaths")) || (section=="[ADDON]" && key=="AddonPath"))line=key+'='+PackagePaths(value,package);
                if(section=="[GENERAL]" && key=="PresetPath") {
                    const auto original=ngx_environment::Resolve(package,value),preset=state/L"ReShadePreset.ini";
                    if(std::filesystem::is_regular_file(original) && !std::filesystem::exists(preset))std::filesystem::copy_file(original,preset);
                    line=key+'='+input_probe::Utf8(preset.native());
                }
            }
            output<<line<<'\n';
        }
        text=output.str();
    } else {
        text="[GENERAL]\nEffectSearchPaths=\nTextureSearchPaths=\n";
        if(!package.empty())text+="[ADDON]\nAddonPath="+input_probe::Utf8(package.native())+"\n";
    }
    std::ofstream file(target,std::ios::binary);file<<text;file.close();
    if(!file)throw std::runtime_error("Lane ReShade configuration write failed: "+input_probe::Utf8(target.native()));
    return true;
}
}
