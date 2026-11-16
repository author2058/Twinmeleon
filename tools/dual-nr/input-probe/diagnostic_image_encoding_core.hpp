#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wrl/client.h>
#include <stdexcept>
#include <cstdio>
#include <wincodec.h>
#include <string>
#include <algorithm>
#include <cwctype>

namespace diagnostic_image_encoder {
using Microsoft::WRL::ComPtr;
inline void Check(HRESULT result, const char* operation) { if(FAILED(result)) { char message[256]{}; sprintf_s(message, "%s HRESULT=0x%08X", operation, static_cast<unsigned>(result)); throw std::runtime_error(message); } }
// Paused evidence only. Encode directly; never write an intermediate bitmap file.
inline std::string EncodeDiagnosticImage(const char* path, unsigned width, unsigned height, unsigned char* bgra) {
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, nullptr, 0);
    if (!count) throw std::runtime_error("Diagnostic image path is not UTF-8");
    std::wstring filename(count, L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, filename.data(), count)) throw std::runtime_error("Diagnostic image path conversion failed");
    const auto dot = filename.find_last_of(L'.');
    auto extension = dot == std::wstring::npos ? L"" : filename.substr(dot, filename.size()-dot-1);
    std::transform(extension.begin(), extension.end(), extension.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    const bool png = extension == L".png";
    if (!png && extension != L".jpg" && extension != L".jpeg" && extension != L".webp") throw std::runtime_error("Diagnostic image requires efficient .webp/.jpg or lossless .png");
    struct Apartment {
        bool initialized;
        Apartment() {
            const auto result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            initialized = SUCCEEDED(result);
            if (!initialized && result != RPC_E_CHANGED_MODE) Check(result, "Diagnostic COM initialize");
        }
        ~Apartment() { if (initialized) CoUninitialize(); }
    } apartment;
    ComPtr<IWICImagingFactory> factory; ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder; ComPtr<IWICBitmapFrameEncode> frame; ComPtr<IPropertyBag2> properties;
    Check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)), "Diagnostic WIC factory");
    bool webp = extension == L".webp";
    bool fallback = false;
    if (webp) {
        constexpr GUID webp_container{0xe094b0e2, 0x67f2, 0x45b3, {0xb0, 0xea, 0x11, 0x53, 0x37, 0xca, 0x7c, 0xf3}};
        const auto result = factory->CreateEncoder(webp_container, nullptr, &encoder);
        if (result == WINCODEC_ERR_COMPONENTNOTFOUND) {
            filename.replace(dot, filename.size()-dot-1, L".jpg");
            webp = false; fallback = true;
        } else Check(result, "Diagnostic WebP encoder");
    }
    if (!encoder) Check(factory->CreateEncoder(png ? GUID_ContainerFormatPng : GUID_ContainerFormatJpeg, nullptr, &encoder), "Diagnostic encoder");
    Check(factory->CreateStream(&stream), "Diagnostic WIC stream");
    Check(stream->InitializeFromFilename(filename.c_str(), GENERIC_WRITE), "Diagnostic image file");
    Check(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache), "Diagnostic encoder initialize");
    Check(encoder->CreateNewFrame(&frame, &properties), "Diagnostic frame");
    if (!png) {
        PROPBAG2 option{}; option.pstrName = const_cast<wchar_t*>(L"ImageQuality");
        VARIANT quality{}; quality.vt = VT_R4; quality.fltVal = webp ? 0.85f : 0.90f;
        Check(properties->Write(1, &option, &quality), "Diagnostic image quality");
    }
    Check(frame->Initialize(properties.Get()), "Diagnostic frame initialize");
    Check(frame->SetSize(width, height), "Diagnostic image dimensions");
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    Check(frame->SetPixelFormat(&format), "Diagnostic pixel format");
    if (png && !IsEqualGUID(format, GUID_WICPixelFormat32bppBGRA)) throw std::runtime_error("Lossless PNG encoder changed the requested BGRA pixel format");
    ComPtr<IWICBitmap> bitmap; ComPtr<IWICFormatConverter> converter;
    Check(factory->CreateBitmapFromMemory(width, height, GUID_WICPixelFormat32bppBGRA, width*4, width*height*4, bgra, &bitmap), "Diagnostic BGRA bitmap");
    Check(factory->CreateFormatConverter(&converter), "Diagnostic converter");
    Check(converter->Initialize(bitmap.Get(), format, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom), "Diagnostic format conversion");
    Check(frame->WriteSource(converter.Get(), nullptr), "Diagnostic image pixels");
    Check(frame->Commit(), "Diagnostic image frame commit");
    Check(encoder->Commit(), "Diagnostic image commit");
    std::string actual_path = path;
    if (fallback) actual_path.replace(actual_path.find_last_of('.'), std::string::npos, ".jpg");
    std::printf("diagnostic_image path=\"%s\" mode=%s quality=%d webp_encoder_missing=%d\n", actual_path.c_str(), png ? "lossless" : "efficient", png ? 0 : webp ? 85 : 90, fallback ? 1 : 0);
    return actual_path;
}
}
