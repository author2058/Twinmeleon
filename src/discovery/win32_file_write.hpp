#pragma once

#include <Windows.h>

#include <algorithm>
#include <cstddef>

namespace twinmeleon
{
[[nodiscard]] inline bool write_all(HANDLE file, const char *data, std::size_t size) noexcept
{
    while (size > 0)
    {
        const DWORD request = static_cast<DWORD>(std::min<std::size_t>(size, MAXDWORD));
        DWORD written = 0;
        if (!WriteFile(file, data, request, &written, nullptr) || written == 0)
            return false;
        data += written;
        size -= written;
    }
    return true;
}
} // namespace twinmeleon
