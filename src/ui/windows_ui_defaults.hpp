#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <string>
#include <system_error>
#include <vector>

namespace twinmeleon::ui {
inline void check_windows_ui_query(BOOL result,const char* operation) {
    if(!result)throw std::system_error(static_cast<int>(GetLastError()),std::system_category(),operation);
}
inline const std::wstring& windows_message_font_family() {
    static const auto family=[] {
        NONCLIENTMETRICSW metrics{};metrics.cbSize=sizeof(metrics);
        check_windows_ui_query(SystemParametersInfoW(SPI_GETNONCLIENTMETRICS,sizeof(metrics),&metrics,0),"Query Windows message-box UI font");
        return std::wstring(metrics.lfMessageFont.lfFaceName);
    }();
    return family;
}
inline const std::vector<std::wstring>& windows_ui_languages() {
    static const auto languages=[] {
        ULONG count=0,characters=0;
        check_windows_ui_query(GetUserPreferredUILanguages(MUI_LANGUAGE_NAME,&count,nullptr,&characters),"Measure Windows user UI language preferences");
        std::wstring buffer(characters,L'\0');
        check_windows_ui_query(GetUserPreferredUILanguages(MUI_LANGUAGE_NAME,&count,buffer.data(),&characters),"Query Windows user UI language preferences");
        std::vector<std::wstring> result;
        for(size_t offset=0;offset<buffer.size() && buffer[offset];offset+=result.back().size()+1)result.emplace_back(buffer.data()+offset);
        if(result.empty())throw std::runtime_error("Windows returned no user UI language preference");
        return result;
    }();
    return languages;
}
inline bool preferred_chinese_ui(const std::vector<std::wstring>& languages) {
    // Match the existing two product translations in Windows' preference order;
    // this does not map languages to font names or add unsupported translations.
    for(const auto& language:languages) {
        if(language==L"zh" || language.starts_with(L"zh-"))return true;
        if(language==L"en" || language.starts_with(L"en-"))return false;
    }
    return false;
}
}
