#pragma once

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

namespace twinmeleon
{
// Read bytes without decoding: each TWAB parser enforces its own UTF-8/BOM contract.
[[nodiscard]] inline bool read_preset_text(const wchar_t *path, std::string &content)
{
    if (path == nullptr || *path == L'\0')
        return false;
    std::ifstream stream(std::filesystem::path(path), std::ios::binary);
    if (!stream)
        return false;
    content.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
    return true;
}

[[nodiscard]] inline std::string_view trim_line_cr(std::string_view line) noexcept
{
    if (!line.empty() && line.back() == '\r')
        line.remove_suffix(1);
    return line;
}
} // namespace twinmeleon
