#include "runtime_preset_metadata.hpp"

#include <Windows.h>
#include <bcrypt.h>

#include <array>
#include <charconv>
#include <vector>

namespace twinmeleon
{
namespace
{
bool valid_identifier(std::string_view value) noexcept
{
    if (value.empty())
        return false;
    for (const char character : value)
    {
        const bool accepted =
            (character >= 'a' && character <= 'z') ||
            (character >= 'A' && character <= 'Z') ||
            (character >= '0' && character <= '9') ||
            character == '.' || character == '_' || character == '-';
        if (!accepted)
            return false;
    }
    return true;
}

bool normalize_sha256(std::string_view value, std::string &normalized)
{
    if (value.size() != 64)
        return false;
    normalized.clear();
    normalized.reserve(64);
    for (char character : value)
    {
        if (character >= 'a' && character <= 'f')
            character = static_cast<char>(character - 'a' + 'A');
        const bool hexadecimal =
            (character >= '0' && character <= '9') ||
            (character >= 'A' && character <= 'F');
        if (!hexadecimal)
            return false;
        normalized.push_back(character);
    }
    return true;
}

bool parse_positive_uint32(std::string_view value, std::uint32_t &parsed) noexcept
{
    if (value.empty())
        return false;
    std::uint64_t temporary = 0;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), temporary, 10);
    if (result.ec != std::errc() || result.ptr != value.data() + value.size() ||
        temporary == 0 || temporary > UINT32_MAX)
    {
        return false;
    }
    parsed = static_cast<std::uint32_t>(temporary);
    return true;
}

bool parse_capabilities(std::string_view value, std::uint32_t &capabilities) noexcept
{
    capabilities = runtime_capability_none;
    if (value.empty())
        return false;
    while (!value.empty())
    {
        const std::size_t comma = value.find(',');
        const std::string_view item = value.substr(0, comma);
        std::uint32_t capability = runtime_capability_none;
        if (item == "full_a")
            capability = runtime_capability_full_a;
        else if (item == "full_b")
            capability = runtime_capability_full_b;
        else if (item == "wipe")
            capability = runtime_capability_wipe;
        else if (item == "independent_audience_layout")
            capability = runtime_capability_independent_audience_layout;
        else if (item == "tool_ui_layer")
            capability = runtime_capability_tool_ui_layer;
        else
            return false;
        if ((capabilities & capability) != 0)
            return false;
        capabilities |= capability;
        if (comma == std::string_view::npos)
            break;
        value.remove_prefix(comma + 1);
    }
    return capabilities != runtime_capability_none;
}

bool valid_verification(std::string_view value) noexcept
{
    if (value.empty())
        return false;
    while (!value.empty())
    {
        const std::size_t comma = value.find(',');
        const std::string_view item = value.substr(0, comma);
        if (item != "off_absent" && item != "on_unique" && item != "repeat_on" &&
            item != "cross_environment" && item != "visual" && item != "hook_intact")
        {
            return false;
        }
        if (comma == std::string_view::npos)
            break;
        value.remove_prefix(comma + 1);
    }
    return true;
}

bool current_process_path(std::wstring &path)
{
    std::vector<wchar_t> buffer(1024);
    while (buffer.size() <= 32768)
    {
        const DWORD length = GetModuleFileNameW(
            nullptr,
            buffer.data(),
            static_cast<DWORD>(buffer.size()));
        if (length == 0)
            return false;
        if (length < buffer.size() - 1)
        {
            path.assign(buffer.data(), length);
            return true;
        }
        buffer.resize(buffer.size() * 2);
    }
    return false;
}

bool sha256_file(const wchar_t *path, std::string &hash) noexcept
{
    HANDLE file = CreateFileW(
        path,
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
        nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;

    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hashing = nullptr;
    std::vector<unsigned char> hash_object;
    std::array<unsigned char, 32> digest = {};
    bool succeeded = false;
    do
    {
        if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
            break;
        DWORD object_bytes = 0;
        DWORD result_bytes = 0;
        if (BCryptGetProperty(
                algorithm,
                BCRYPT_OBJECT_LENGTH,
                reinterpret_cast<PUCHAR>(&object_bytes),
                sizeof(object_bytes),
                &result_bytes,
                0) < 0 ||
            result_bytes != sizeof(object_bytes))
        {
            break;
        }
        hash_object.resize(object_bytes);
        if (BCryptCreateHash(
                algorithm,
                &hashing,
                hash_object.data(),
                static_cast<ULONG>(hash_object.size()),
                nullptr,
                0,
                0) < 0)
        {
            break;
        }

        // This can run from a render callback on a host with a 1 MB thread stack.
        std::array<unsigned char, 64 * 1024> buffer = {};
        for (;;)
        {
            DWORD read = 0;
            if (!ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr))
                break;
            if (read == 0)
            {
                if (BCryptFinishHash(
                        hashing,
                        digest.data(),
                        static_cast<ULONG>(digest.size()),
                        0) >= 0)
                {
                    static constexpr char hexadecimal[] = "0123456789ABCDEF";
                    hash.resize(digest.size() * 2);
                    for (std::size_t index = 0; index < digest.size(); ++index)
                    {
                        hash[index * 2] = hexadecimal[digest[index] >> 4U];
                        hash[index * 2 + 1] = hexadecimal[digest[index] & 0x0FU];
                    }
                    succeeded = true;
                }
                break;
            }
            if (BCryptHashData(hashing, buffer.data(), read, 0) < 0)
                break;
        }
    } while (false);

    if (hashing != nullptr)
        BCryptDestroyHash(hashing);
    if (algorithm != nullptr)
        BCryptCloseAlgorithmProvider(algorithm, 0);
    CloseHandle(file);
    return succeeded;
}
} // namespace

bool sha256_utf8(std::string_view value, std::string &hash) noexcept
{
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hashing = nullptr;
    std::vector<unsigned char> hash_object;
    std::array<unsigned char, 32> digest = {};
    bool succeeded = false;
    do
    {
        if (value.size() > ULONG_MAX ||
            BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        {
            break;
        }
        DWORD object_bytes = 0;
        DWORD result_bytes = 0;
        if (BCryptGetProperty(
                algorithm,
                BCRYPT_OBJECT_LENGTH,
                reinterpret_cast<PUCHAR>(&object_bytes),
                sizeof(object_bytes),
                &result_bytes,
                0) < 0 ||
            result_bytes != sizeof(object_bytes))
        {
            break;
        }
        hash_object.resize(object_bytes);
        if (BCryptCreateHash(
                algorithm,
                &hashing,
                hash_object.data(),
                static_cast<ULONG>(hash_object.size()),
                nullptr,
                0,
                0) < 0 ||
            BCryptHashData(
                hashing,
                reinterpret_cast<PUCHAR>(const_cast<char *>(value.data())),
                static_cast<ULONG>(value.size()),
                0) < 0 ||
            BCryptFinishHash(
                hashing,
                digest.data(),
                static_cast<ULONG>(digest.size()),
                0) < 0)
        {
            break;
        }
        static constexpr char hexadecimal[] = "0123456789abcdef";
        hash.resize(digest.size() * 2);
        for (std::size_t index = 0; index < digest.size(); ++index)
        {
            hash[index * 2] = hexadecimal[digest[index] >> 4U];
            hash[index * 2 + 1] = hexadecimal[digest[index] & 0x0FU];
        }
        succeeded = true;
    } while (false);

    if (hashing != nullptr)
        BCryptDestroyHash(hashing);
    if (algorithm != nullptr)
        BCryptCloseAlgorithmProvider(algorithm, 0);
    if (!succeeded)
        hash.clear();
    return succeeded;
}

bool runtime_preset_environment::valid() const noexcept
{
    return executable_sha256.size() == 64;
}

runtime_preset_environment runtime_preset_environment::current_process() noexcept
{
    runtime_preset_environment environment;
    std::wstring path;
    if (current_process_path(path))
        sha256_file(path.c_str(), environment.executable_sha256);
    return environment;
}

void runtime_preset_metadata::reset() noexcept
{
    preset_id_.clear();
    preset_version_ = 0;
    scope_label_.clear();
    scope_kind_ = runtime_preset_scope_kind::legacy;
    scope_executable_sha256_.clear();
    confidence_ = runtime_preset_confidence::unspecified;
    capture_semantics_ = runtime_capture_semantics::unspecified;
    capabilities_ = runtime_capability_none;
    verification_.clear();
    known_limitations_.clear();
    required_sequence_sha256_.clear();
    derived_from_preset_sha256_.clear();
    derived_from_template_candidate_id_.clear();
    derived_from_binding_id_.clear();
    derived_from_trace_sha256_.clear();
    saw_capabilities_ = false;
}

bool runtime_preset_metadata::parse_field(
    std::string_view key,
    std::string_view value,
    bool &recognized) noexcept
{
    recognized = true;
    if (key == "preset_id")
    {
        if (!valid_identifier(value))
            return false;
        preset_id_.assign(value);
    }
    else if (key == "preset_version")
    {
        if (!parse_positive_uint32(value, preset_version_))
            return false;
    }
    else if (key == "scope_label")
    {
        if (value.empty())
            return false;
        scope_label_.assign(value);
    }
    else if (key == "scope_kind")
    {
        if (value == "technology")
            scope_kind_ = runtime_preset_scope_kind::technology;
        else if (value == "engine")
            scope_kind_ = runtime_preset_scope_kind::engine;
        else if (value == "game")
            scope_kind_ = runtime_preset_scope_kind::game;
        else if (value == "game_version")
            scope_kind_ = runtime_preset_scope_kind::game_version;
        else
            return false;
    }
    else if (key == "scope_executable_sha256")
    {
        if (!normalize_sha256(value, scope_executable_sha256_))
            return false;
    }
    else if (key == "confidence")
    {
        if (value == "low")
            confidence_ = runtime_preset_confidence::low;
        else if (value == "medium")
            confidence_ = runtime_preset_confidence::medium;
        else if (value == "high")
            confidence_ = runtime_preset_confidence::high;
        else
            return false;
    }
    else if (key == "capture_semantics")
    {
        if (value == "pre_downstream_pair")
            capture_semantics_ = runtime_capture_semantics::pre_downstream_pair;
        else if (value == "post_pipeline_pair")
            capture_semantics_ = runtime_capture_semantics::post_pipeline_pair;
        else
            return false;
    }
    else if (key == "capabilities")
    {
        if (!parse_capabilities(value, capabilities_))
            return false;
        saw_capabilities_ = true;
    }
    else if (key == "verification")
    {
        if (!valid_verification(value))
            return false;
        verification_.assign(value);
    }
    else if (key == "known_limitations")
    {
        if (value.empty())
            return false;
        known_limitations_.assign(value);
    }
    else if (key == "required_sequence_sha256")
    {
        if (!normalize_sha256(value, required_sequence_sha256_))
            return false;
    }
    else if (key == "derived_from_preset_sha256")
    {
        if (!normalize_sha256(value, derived_from_preset_sha256_))
            return false;
    }
    else if (key == "derived_from_template_candidate_id")
    {
        if (!valid_identifier(value))
            return false;
        derived_from_template_candidate_id_.assign(value);
    }
    else if (key == "derived_from_binding_id")
    {
        if (value.empty() || value.find_first_of("\r\n") != std::string_view::npos)
            return false;
        derived_from_binding_id_.assign(value);
    }
    else if (key == "derived_from_trace_sha256")
    {
        if (!normalize_sha256(value, derived_from_trace_sha256_))
            return false;
    }
    else
    {
        recognized = false;
    }
    return true;
}

bool runtime_preset_metadata::complete_for_schema3() const noexcept
{
    const bool valid_scope = scope_kind_ == runtime_preset_scope_kind::technology ||
        scope_kind_ == runtime_preset_scope_kind::engine ||
        scope_kind_ == runtime_preset_scope_kind::game ||
        scope_kind_ == runtime_preset_scope_kind::game_version;
    const bool valid_scope_hash =
        scope_kind_ != runtime_preset_scope_kind::game_version ||
        scope_executable_sha256_.size() == 64;
    const bool has_any_derivation = !derived_from_preset_sha256_.empty() ||
        !derived_from_template_candidate_id_.empty() ||
        !derived_from_binding_id_.empty() || !derived_from_trace_sha256_.empty();
    const bool valid_derivation = !has_any_derivation ||
        (derived_from_preset_sha256_.size() == 64 &&
            !derived_from_template_candidate_id_.empty() &&
            !derived_from_binding_id_.empty() &&
            derived_from_trace_sha256_.size() == 64);
    return !preset_id_.empty() && preset_version_ != 0 && !scope_label_.empty() &&
        valid_scope && valid_scope_hash && valid_derivation &&
        confidence_ != runtime_preset_confidence::unspecified &&
        capture_semantics_ != runtime_capture_semantics::unspecified &&
        saw_capabilities_ && !verification_.empty() && !known_limitations_.empty() &&
        required_sequence_sha256_.size() == 64;
}

bool runtime_preset_metadata::requires_environment_gate() const noexcept
{
    return scope_kind_ == runtime_preset_scope_kind::game_version;
}

bool runtime_preset_metadata::matches(
    const runtime_preset_environment &environment) const noexcept
{
    if (!requires_environment_gate())
        return true;
    return environment.valid() &&
        scope_executable_sha256_ == environment.executable_sha256;
}
} // namespace twinmeleon
