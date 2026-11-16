#include "shader_probe.hpp"
#include "../../diagnostics/shader_probe_identity.hpp"
#include "../../discovery/fnv1a.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <reshade.hpp>
#include <wrl/client.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cwchar>

namespace twinmeleon
{
namespace
{
using Microsoft::WRL::ComPtr;
std::array<wchar_t, 2048> directory = {};
std::array<unsigned long long, 8> sizes = {};
std::atomic<unsigned int> exports = 0;

bool write_blob(const wchar_t *stem, const wchar_t *extension, const void *data, size_t size)
{
    wchar_t path[4096] = {};
    if (_snwprintf_s(path, _TRUNCATE, L"%s\\%s.%s", directory.data(), stem, extension) < 0)
    {
        reshade::log::message(reshade::log::level::error, "Twmn shader probe: output path too long.");
        return false;
    }
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
    {
        char message[128] = {};
        sprintf_s(message, "Twmn shader probe: CreateFile failed, error=%lu.", GetLastError());
        reshade::log::message(reshade::log::level::error, message);
        return false;
    }
    DWORD written = 0;
    const bool ok = size <= MAXDWORD && WriteFile(file, data, static_cast<DWORD>(size), &written, nullptr)
        && written == size;
    const DWORD error = ok ? ERROR_SUCCESS : GetLastError();
    const bool closed = CloseHandle(file) != FALSE;
    if (!ok || !closed)
    {
        char message[160] = {};
        sprintf_s(message, "Twmn shader probe: output failed, write_error=%lu, written=%lu, close_ok=%u.",
                  error, written, closed ? 1U : 0U);
        reshade::log::message(reshade::log::level::error, message);
    }
    return ok && closed;
}

void on_pipeline(reshade::api::device *device, reshade::api::pipeline_layout layout,
                 uint32_t count, const reshade::api::pipeline_subobject *objects,
                 reshade::api::pipeline pipeline)
{
    if (device->get_api() != reshade::api::device_api::d3d12 || pipeline.handle == 0)
        return;
    // init_pipeline also reports ID3D12StateObject (ray tracing); its vtable
    // must never be treated as ID3D12PipelineState.
    ComPtr<ID3D12PipelineState> native;
    if (FAILED(reinterpret_cast<IUnknown *>(pipeline.handle)->QueryInterface(IID_PPV_ARGS(&native))))
        return;
    ComPtr<ID3DBlob> cache;
    if (FAILED(native->GetCachedBlob(&cache)) || cache == nullptr)
        return;
    bool selected = false;
    for (auto size : sizes)
        selected |= size != 0 && size == cache->GetBufferSize();
    if (!selected)
        return;
    const unsigned int ordinal = exports.fetch_add(1);
    if (ordinal >= 32)
    {
        if (ordinal == 32)
            reshade::log::message(reshade::log::level::error, "Twmn shader probe: 32-pipeline export limit reached.");
        return;
    }
    const auto cache_hash = fnv1a(cache->GetBufferPointer(), cache->GetBufferSize());
    shader_probe_identity identity;
    for (uint32_t i = 0; i < count; ++i)
    {
        const auto type = objects[i].type;
        if (type != reshade::api::pipeline_subobject_type::vertex_shader &&
            type != reshade::api::pipeline_subobject_type::pixel_shader &&
            type != reshade::api::pipeline_subobject_type::geometry_shader)
            continue;
        if (objects[i].count != 1 || objects[i].data == nullptr)
            continue;
        const auto &shader = *static_cast<const reshade::api::shader_desc *>(objects[i].data);
        if (shader.code == nullptr || shader.code_size == 0)
            continue;
        if (type == reshade::api::pipeline_subobject_type::pixel_shader)
            identity.pixel_shader_hash = fnv1a(shader.code, shader.code_size);
        if (type == reshade::api::pipeline_subobject_type::vertex_shader)
            identity.vertex_shader_hash = fnv1a(shader.code, shader.code_size);
        wchar_t stem[160] = {};
        _snwprintf_s(stem, _TRUNCATE, L"p%u-cache%llu-stage%u-shader%llu", ordinal,
            cache_hash, static_cast<unsigned int>(type), fnv1a(shader.code, shader.code_size));
        if (!write_blob(stem, L"bin", shader.code, shader.code_size))
            continue;
        ComPtr<ID3DBlob> assembly;
        const HRESULT hr = D3DDisassemble(shader.code, shader.code_size, 0, nullptr, &assembly);
        if (SUCCEEDED(hr) && assembly != nullptr)
            write_blob(stem, L"asm.txt", assembly->GetBufferPointer(), assembly->GetBufferSize());
        char message[320] = {};
        sprintf_s(message,
            "Twmn shader probe: ordinal=%u cache_hash=%llu cache_bytes=%zu stage=%u shader_bytes=%zu layout=%llu disassemble_hr=0x%08lx.",
            ordinal, cache_hash, cache->GetBufferSize(), static_cast<unsigned int>(type),
            shader.code_size, layout.handle, static_cast<unsigned long>(hr));
        reshade::log::message(FAILED(hr) ? reshade::log::level::error : reshade::log::level::info, message);
    }
    if (FAILED(native->SetPrivateData(shader_probe_identity_guid, sizeof(identity), &identity)))
        reshade::log::message(reshade::log::level::error, "Twmn shader probe: could not attach PSO shader identity.");
}
}

void register_shader_probe()
{
    const DWORD length = GetEnvironmentVariableW(L"TWMN_SHADER_PROBE_DIR", directory.data(),
                                                static_cast<DWORD>(directory.size()));
    if (length == 0)
        return;
    wchar_t filter[256] = {};
    const DWORD filter_length = GetEnvironmentVariableW(L"TWMN_SHADER_PROBE_CACHED_BYTES", filter, 256);
    if (length >= directory.size() || filter_length == 0 || filter_length >= 256)
    {
        reshade::log::message(reshade::log::level::error, "Twmn shader probe: invalid diagnostic environment.");
        return;
    }
    wchar_t *cursor = filter;
    size_t index = 0;
    while (*cursor != L'\0' && index < sizes.size())
    {
        wchar_t *end = nullptr;
        const auto value = _wcstoui64(cursor, &end, 10);
        if (end == cursor || value == 0 || (*end != L'\0' && *end != L','))
            break;
        sizes[index++] = value;
        cursor = *end == L',' ? end + 1 : end;
    }
    if (*cursor != L'\0' || index == 0)
    {
        reshade::log::message(reshade::log::level::error, "Twmn shader probe: invalid cached-byte filter.");
        return;
    }
    reshade::register_event<reshade::addon_event::init_pipeline>(on_pipeline);
    reshade::log::message(reshade::log::level::info, "Twmn shader probe: diagnostic export enabled (max 32 pipelines).");
}
}
