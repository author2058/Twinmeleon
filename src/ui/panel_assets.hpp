#pragma once
#include <windows.h>
#include <shellapi.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <map>
#include <string>
#include <vector>
#include <stdexcept>
#include <algorithm>
#include <cstring>
#include <array>
#include "panel_text_rasterizer.hpp"

namespace twinmeleon::ui {
// CPU work here rasterizes static UI labels/assets, never a game framebuffer.
class panel_assets {
    struct image { reshade::api::resource texture{}; reshade::api::resource_view view{}; float width=0,height=0; };
    reshade::api::device* device_=nullptr;
    HMODULE module_=nullptr;
    std::map<std::string,image> labels_;
    std::map<std::string,ImVec2> sizes_;
    std::map<std::string,float> edit_advances_;
    std::map<std::string,std::vector<std::string>> wrapped_;
    std::array<image,7> brand_;
    panel_text_rasterizer text_;
    static std::wstring wide(const std::string& text) {
        const int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),nullptr,0);
        if(!count && !text.empty()) throw std::runtime_error("UI label is not UTF-8");
        std::wstring result(count,L'\0');
        MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),result.data(),count);
        return result;
    }
    image upload(unsigned width,unsigned height,const unsigned char* pixels) {
        image result; result.width=static_cast<float>(width); result.height=static_cast<float>(height);
        const reshade::api::resource_desc desc(width,height,1,1,reshade::api::format::r8g8b8a8_unorm,1,reshade::api::memory_heap::default_,reshade::api::resource_usage::shader_resource);
        const reshade::api::subresource_data data{const_cast<unsigned char*>(pixels),width*4,width*height*4};
        if(!device_->create_resource(desc,&data,reshade::api::resource_usage::shader_resource,&result.texture)) throw std::runtime_error("UI image upload failed");
        if(!device_->create_resource_view(result.texture,reshade::api::resource_usage::shader_resource,reshade::api::resource_view_desc(reshade::api::format::r8g8b8a8_unorm),&result.view)) {
            device_->destroy_resource(result.texture); throw std::runtime_error("UI image view failed");
        }
        return result;
    }
    image& label(const std::string& text,unsigned size,bool bold=false) {
        const auto key=std::to_string(size)+(bold?":bold:":":")+text;
        if(auto it=labels_.find(key);it!=labels_.end()) return it->second;
        const auto bitmap=text_.rasterize(wide(text),size,bold);
        return labels_.emplace(key,upload(bitmap.width,bitmap.height,bitmap.rgba.data())).first->second;
    }
    void load_images(unsigned first,unsigned count) {
        Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
        const auto com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        struct com_scope { HRESULT result; ~com_scope(){if(SUCCEEDED(result)) CoUninitialize();} } comScope{com};
        auto check=[](HRESULT value){if(FAILED(value)) throw std::runtime_error("UI image WIC decoding failed");};
        check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)));
        for(unsigned i=first;i<first+count;++i) {
            const auto resource=FindResourceW(module_,MAKEINTRESOURCEW(101+i),MAKEINTRESOURCEW(10));
            if(!resource)throw std::runtime_error("Twinmeleon UI image resource is missing: "+std::to_string(101+i));
            const auto bytes=LockResource(LoadResource(module_,resource));const auto length=SizeofResource(module_,resource);
            Microsoft::WRL::ComPtr<IWICStream> stream;check(factory->CreateStream(&stream));check(stream->InitializeFromMemory(static_cast<BYTE*>(const_cast<void*>(bytes)),length));
            Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;check(factory->CreateDecoderFromStream(stream.Get(),nullptr,WICDecodeMetadataCacheOnLoad,&decoder));
            Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;check(decoder->GetFrame(0,&frame));
            Microsoft::WRL::ComPtr<IWICFormatConverter> convert;check(factory->CreateFormatConverter(&convert));
            check(convert->Initialize(frame.Get(),GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));
            UINT width=0,height=0;check(convert->GetSize(&width,&height));std::vector<unsigned char> rgba(width*height*4);check(convert->CopyPixels(nullptr,width*4,static_cast<UINT>(rgba.size()),rgba.data()));
            // Community marks share one alpha mask for idle and hover colors.
            if(i>=3 && i<6)for(size_t pixel=0;pixel<rgba.size();pixel+=4)rgba[pixel]=rgba[pixel+1]=rgba[pixel+2]=255;
            brand_[i]=upload(width,height,rgba.data());
        }
    }
public:
    bool owns_view(std::uint64_t id) const {
        for(const auto& value:brand_)if(value.view.handle==id)return true;
        for(const auto& [key,value]:labels_)if(value.view.handle==id)return true;
        return false;
    }
    void reset() {
        if(device_) {
            for(auto& [key,value]:labels_) { device_->destroy_resource_view(value.view); device_->destroy_resource(value.texture); }
            for(auto& value:brand_) { if(value.view.handle)device_->destroy_resource_view(value.view);if(value.texture.handle)device_->destroy_resource(value.texture); }
        }
        labels_.clear(); sizes_.clear(); edit_advances_.clear(); wrapped_.clear(); brand_={}; device_=nullptr;module_=nullptr;
    }
    void initialize(reshade::api::device* device,HMODULE module) {
        if(device_==device) return;
        reset(); device_=device;module_=module;
        load_images(0,6);
    }
    ImVec2 measure(const std::string& text,unsigned size=16,bool bold=false) {
        const auto key=std::to_string(size)+(bold?":bold:":":")+text;if(auto found=sizes_.find(key);found!=sizes_.end())return found->second;
        const auto extent=text_.measure(wide(text),size,bold);
        return sizes_.emplace(key,ImVec2(static_cast<float>(extent.first),static_cast<float>(extent.second))).first->second;
    }
    panel_text_rasterizer::ink_metrics text_ink(unsigned size=14) {return text_.text_ink(size);}
    const std::vector<std::string>& wrap_lines(const std::string& text,unsigned size,float width) {
        width=std::round(width);const auto key=std::to_string(size)+":"+std::to_string(width)+":"+text;
        if(const auto found=wrapped_.find(key);found!=wrapped_.end())return found->second;
        std::vector<std::string> lines;
        for(const auto& line:text_.wrap_lines(wide(text),size,width)) {
            const auto count=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,line.data(),static_cast<int>(line.size()),nullptr,0,nullptr,nullptr);
            if(!count&&!line.empty())throw std::runtime_error("UI wrapped line is not valid Unicode");
            std::string value(count,'\0');WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,line.data(),static_cast<int>(line.size()),value.data(),count,nullptr,nullptr);lines.push_back(std::move(value));
        }
        return wrapped_.emplace(key,std::move(lines)).first->second;
    }
    void draw_to(ImDrawList* target,const std::string& text,ImVec2 pos,ImU32 color=IM_COL32(242,244,248,255),unsigned size=16,bool bold=false) {
        if(text.empty()) return; auto& value=label(text,size,bold);
        pos.x=std::round(pos.x);pos.y=std::round(pos.y);
        target->AddImage(value.view.handle,pos,ImVec2(pos.x+value.width,pos.y+value.height),ImVec2(0,0),ImVec2(1,1),color);
    }
    void draw(const std::string& text,ImVec2 pos,ImU32 color=IM_COL32(242,244,248,255),unsigned size=16,bool bold=false) {
        draw_to(ImGui::GetWindowDrawList(),text,pos,color,size,bold);
    }
    static size_t edit_glyph_bytes(const std::string& value,size_t offset) {
        const auto byte=static_cast<unsigned char>(value[offset]);return byte<0x80?1:byte<0xe0?2:byte<0xf0?3:4;
    }
    // Editable captions and numbers share normal controls' 16px DirectWrite
    // face. Cache glyphs, never a new whole-string texture for every keystroke.
    float edit_advance(const std::string& value) {
        float width=0;for(size_t offset=0;offset<value.size();) {
            const auto bytes=edit_glyph_bytes(value,offset);const auto glyph=value.substr(offset,bytes);offset+=bytes;
            auto [item,inserted]=edit_advances_.try_emplace(glyph,0.0F);
            if(inserted)item->second=text_.advance(wide(glyph),16);
            width+=item->second;
        }
        return width;
    }
    void draw_edit_text(const std::string& value,ImVec2 pos,ImU32 color) {
        for(size_t offset=0;offset<value.size();){const auto bytes=edit_glyph_bytes(value,offset);const auto glyph=value.substr(offset,bytes);offset+=bytes;draw(glyph,pos,color);pos.x+=edit_advance(glyph);}
    }
    int edit_hit_test(const std::string& value,float x) {
        float edge=0;
        for(size_t offset=0;offset<value.size();) {
            const auto bytes=edit_glyph_bytes(value,offset);const float width=edit_advance(value.substr(offset,bytes));
            if(x<edge+width/2)return static_cast<int>(offset);
            edge+=width;offset+=bytes;
        }
        return static_cast<int>(value.size());
    }
    void logo(ImVec2 pos,float size=56) { ImGui::GetWindowDrawList()->AddImage(brand_[0].view.handle,pos,ImVec2(pos.x+size,pos.y+size)); }
    void wordmark(ImVec2 pos,bool chinese) {
        const auto& value=brand_[chinese?1:2];pos.x=std::round(pos.x);pos.y=std::round(pos.y);
        ImGui::GetWindowDrawList()->AddImage(value.view.handle,pos,ImVec2(pos.x+value.width,pos.y+value.height));
    }
    void community_image(unsigned index,ImVec2 pos,float size,ImU32 color=IM_COL32_WHITE) {
        auto& value=brand_.at(3+index);
        // The large QR texture is needed only while its invitation is visible.
        if(!value.view.handle)load_images(3+index,1);
        ImGui::GetWindowDrawList()->AddImage(value.view.handle,pos,ImVec2(pos.x+size,pos.y+size),ImVec2(0,0),ImVec2(1,1),color);
    }
};
}
