#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cfloat>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>
#include "windows_ui_defaults.hpp"
#pragma comment(lib,"dwrite.lib")
#pragma comment(lib,"gdi32.lib")

namespace twinmeleon::ui {
// Windows supplies the font and shaping implementation; no font is bundled.
// Grayscale coverage does not depend on the monitor's subpixel arrangement.
class panel_text_rasterizer {
public:
    struct text_metrics {float height,baseline,top;};
    struct ink_metrics {float top,bottom,bitmap_height;};
private:
    template<class T> using ptr=Microsoft::WRL::ComPtr<T>;
    ptr<IDWriteFactory> factory_;
    ptr<IDWriteGdiInterop> interop_;
    ptr<IDWriteRenderingParams> rendering_;
    DWRITE_FONT_METRICS font_metrics_{};
    std::wstring family_=windows_message_font_family();
    std::wstring locale_=windows_ui_languages().front();
    bool bold_=false,italic_=false;
    std::map<unsigned,ink_metrics> ink_metrics_;
    static void check(HRESULT result,const char* operation) {
        if(FAILED(result))throw std::runtime_error(std::string(operation)+": HRESULT="+std::to_string(static_cast<unsigned long>(result)));
    }
    struct layout {ptr<IDWriteTextLayout> text;unsigned width=0,height=0;float x=0,y=0;};
    void initialize() {
        if(!factory_) {
            check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),reinterpret_cast<IUnknown**>(factory_.GetAddressOf())),"UI DirectWrite factory");
            check(factory_->GetGdiInterop(&interop_),"UI font bitmap interop");
            ptr<IDWriteRenderingParams> defaults;check(factory_->CreateRenderingParams(&defaults),"UI text rendering parameters");
            check(factory_->CreateCustomRenderingParams(defaults->GetGamma(),defaults->GetEnhancedContrast(),0,DWRITE_PIXEL_GEOMETRY_FLAT,DWRITE_RENDERING_MODE_GDI_CLASSIC,&rendering_),"UI grayscale text parameters");
            ptr<IDWriteFontCollection> fonts;check(factory_->GetSystemFontCollection(&fonts),"UI font collection");
            UINT32 index=0;BOOL found=FALSE;check(fonts->FindFamilyName(family_.c_str(),&index,&found),"UI font family lookup");
            if(!found)throw std::runtime_error("Selected system font family is missing");
            ptr<IDWriteFontFamily> family;check(fonts->GetFontFamily(index,&family),"UI font family");
            ptr<IDWriteFont> font;check(family->GetFirstMatchingFont(bold_?DWRITE_FONT_WEIGHT_BOLD:DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STRETCH_NORMAL,italic_?DWRITE_FONT_STYLE_ITALIC:DWRITE_FONT_STYLE_NORMAL,&font),"UI font metrics");
            font->GetMetrics(&font_metrics_);
        }
    }
    ptr<IDWriteTextFormat> text_format(unsigned pixels,bool bold,DWRITE_WORD_WRAPPING wrapping) {
        initialize();
        ptr<IDWriteTextFormat> format;
        check(factory_->CreateTextFormat(family_.c_str(),nullptr,(bold||bold_)?DWRITE_FONT_WEIGHT_BOLD:DWRITE_FONT_WEIGHT_NORMAL,italic_?DWRITE_FONT_STYLE_ITALIC:DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,static_cast<float>(pixels),locale_.c_str(),&format),"UI text format");
        check(format->SetWordWrapping(wrapping),"UI text wrapping");
        const auto line=line_metrics(pixels);
        check(format->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,line.height,line.baseline),"UI integer line baseline");
        return format;
    }
    layout shape(const std::wstring& text,unsigned pixels,bool bold) {
        const auto format=text_format(pixels,bold,DWRITE_WORD_WRAPPING_NO_WRAP);
        layout result;
        // This bitmap is drawn 1:1, not scaled as document text. Match measuring
        // and rendering modes so glyph advances and baselines share its pixel grid.
        check(factory_->CreateGdiCompatibleTextLayout(text.data(),static_cast<UINT32>(text.size()),format.Get(),65536,4096,1,nullptr,FALSE,&result.text),"UI pixel-grid text layout");
        DWRITE_TEXT_METRICS metrics{};DWRITE_OVERHANG_METRICS overhang{};
        check(result.text->GetMetrics(&metrics),"UI text metrics");
        // Overhang is relative to the layout box, not the character advance.
        // Tighten the no-wrap layout before measuring italic ink overshoot;
        // the initial large box otherwise hides its right/bottom extension.
        check(result.text->SetMaxWidth(std::max(1.0F,metrics.widthIncludingTrailingWhitespace)),"UI ink layout width");
        check(result.text->SetMaxHeight(std::max(1.0F,metrics.height)),"UI ink layout height");
        check(result.text->GetOverhangMetrics(&overhang),"UI glyph overhang");
        result.x=1+std::ceil(std::max(0.0F,overhang.left));result.y=1+std::ceil(std::max(0.0F,overhang.top));
        result.width=std::max(1u,static_cast<unsigned>(std::ceil(metrics.widthIncludingTrailingWhitespace+result.x+1+std::max(0.0F,overhang.right))));
        result.height=std::max(1u,static_cast<unsigned>(std::ceil(metrics.height+result.y+1+std::max(0.0F,overhang.bottom))));
        return result;
    }
    class renderer final:public IDWriteTextRenderer {
        IDWriteBitmapRenderTarget* target_;IDWriteRenderingParams* parameters_;
    public:
        renderer(IDWriteBitmapRenderTarget* target,IDWriteRenderingParams* parameters):target_(target),parameters_(parameters){}
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** object)override {
            if(!object)return E_POINTER;
            if(iid==__uuidof(IUnknown)||iid==__uuidof(IDWritePixelSnapping)||iid==__uuidof(IDWriteTextRenderer)){*object=static_cast<IDWriteTextRenderer*>(this);AddRef();return S_OK;}
            *object=nullptr;return E_NOINTERFACE;
        }
        ULONG STDMETHODCALLTYPE AddRef()override{return 1;}
        ULONG STDMETHODCALLTYPE Release()override{return 1;}
        HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*,BOOL* disabled)override{*disabled=FALSE;return S_OK;}
        HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*,DWRITE_MATRIX* matrix)override{*matrix={1,0,0,1,0,0};return S_OK;}
        HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*,FLOAT* pixels)override{*pixels=1;return S_OK;}
        HRESULT STDMETHODCALLTYPE DrawGlyphRun(void*,FLOAT x,FLOAT y,DWRITE_MEASURING_MODE mode,const DWRITE_GLYPH_RUN* run,const DWRITE_GLYPH_RUN_DESCRIPTION*,IUnknown*)override {
            return target_->DrawGlyphRun(x,y,mode,run,parameters_,RGB(255,255,255),nullptr);
        }
        HRESULT STDMETHODCALLTYPE DrawUnderline(void*,FLOAT,FLOAT,const DWRITE_UNDERLINE*,IUnknown*)override{return E_NOTIMPL;}
        HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*,FLOAT,FLOAT,const DWRITE_STRIKETHROUGH*,IUnknown*)override{return E_NOTIMPL;}
        HRESULT STDMETHODCALLTYPE DrawInlineObject(void*,FLOAT,FLOAT,IDWriteInlineObject*,BOOL,BOOL,IUnknown*)override{return E_NOTIMPL;}
    };
public:
    struct bitmap {unsigned width,height;std::vector<unsigned char> rgba;};
    void set_family(const std::wstring& family,bool bold=false,bool italic=false) {
        const auto& resolved=family.empty()?windows_message_font_family():family;
        if(family_==resolved && bold_==bold && italic_==italic)return;
        family_=resolved;bold_=bold;italic_=italic;factory_.Reset();interop_.Reset();rendering_.Reset();ink_metrics_.clear();
    }
    const std::wstring& text_locale()const{return locale_;}
    unsigned pixels_for_line_height(float height) {
        initialize();
        const float units=static_cast<float>(font_metrics_.ascent+font_metrics_.descent+font_metrics_.lineGap);
        return std::max(1U,static_cast<unsigned>(std::floor(height*font_metrics_.designUnitsPerEm/units)));
    }
    unsigned pixels_for_cap_height(float height) {
        initialize();
        return std::max(1U,static_cast<unsigned>(std::round(height*font_metrics_.designUnitsPerEm/font_metrics_.capHeight)));
    }
    std::vector<std::wstring> system_families() {
        initialize();ptr<IDWriteFontCollection> fonts;check(factory_->GetSystemFontCollection(&fonts),"System label fonts");
        std::vector<std::wstring> result;
        for(UINT32 index=0;index<fonts->GetFontFamilyCount();++index) {
            ptr<IDWriteFontFamily> family;check(fonts->GetFontFamily(index,&family),"System label font family");
            ptr<IDWriteLocalizedStrings> names;check(family->GetFamilyNames(&names),"System label font name");
            UINT32 language=0;BOOL found=FALSE;
            for(const auto& preferred:windows_ui_languages()){check(names->FindLocaleName(preferred.c_str(),&language,&found),"System label font locale");if(found)break;}
            if(!found)language=0;
            UINT32 length=0;check(names->GetStringLength(language,&length),"System label font name length");
            std::wstring name(length+1,L'\0');check(names->GetString(language,name.data(),length+1),"System label font name text");name.resize(length);result.push_back(std::move(name));
        }
        std::sort(result.begin(),result.end());return result;
    }
    ink_metrics text_ink(unsigned pixels) {
        if(const auto found=ink_metrics_.find(pixels);found!=ink_metrics_.end())return found->second;
        // Cache the font's actual CJK/Latin ink envelope, not its padded bitmap
        // box. This only rasterizes a static UI reference, never a framebuffer.
        const auto image=rasterize(L"\u56fdAg",pixels,false);
        unsigned top=image.height,bottom=0;
        for(unsigned y=0;y<image.height;++y)for(unsigned x=0;x<image.width;++x)
            if(image.rgba[(static_cast<size_t>(y)*image.width+x)*4+3]){top=std::min(top,y);bottom=std::max(bottom,y+1);}
        return ink_metrics_.emplace(pixels,ink_metrics{static_cast<float>(top),static_cast<float>(bottom),static_cast<float>(image.height)}).first->second;
    }
    text_metrics line_metrics(unsigned pixels) {
        initialize();const float scale=static_cast<float>(pixels)/font_metrics_.designUnitsPerEm;
        const float baseline=std::round(font_metrics_.ascent*scale);
        return {std::ceil((font_metrics_.ascent+font_metrics_.descent+font_metrics_.lineGap)*scale),baseline,
            std::max(0.0F,std::round(1+baseline-font_metrics_.capHeight*scale))};
    }
    std::pair<unsigned,unsigned> measure(const std::wstring& text,unsigned pixels,bool bold) {
        const auto value=shape(text,pixels,bold);return {value.width,value.height};
    }
    std::vector<std::wstring> wrap_lines(const std::wstring& text,unsigned pixels,float width) {
        if(text.empty())return {};
        const auto format=text_format(pixels,false,DWRITE_WORD_WRAPPING_WRAP);
        ptr<IDWriteTextLayout> layout;
        check(factory_->CreateGdiCompatibleTextLayout(text.data(),static_cast<UINT32>(text.size()),format.Get(),std::max(1.0F,width-2),FLT_MAX,1,nullptr,FALSE,&layout),"UI wrapped pixel-grid text layout");
        UINT32 count=0;const auto measured=layout->GetLineMetrics(nullptr,0,&count);
        if(measured!=E_NOT_SUFFICIENT_BUFFER)check(measured,"UI wrapped line count");
        std::vector<DWRITE_LINE_METRICS> metrics(count);check(layout->GetLineMetrics(metrics.data(),count,&count),"UI wrapped line metrics");
        std::vector<std::wstring> lines;size_t offset=0;
        for(const auto& line:metrics) {
            auto value=text.substr(offset,line.length-line.newlineLength);
            while(!value.empty()&&(value.back()==L' '||value.back()==L'\t'))value.pop_back();
            lines.push_back(std::move(value));offset+=line.length;
        }
        return lines;
    }
    float advance(const std::wstring& text,unsigned pixels) {
        const auto value=shape(text,pixels,false);DWRITE_TEXT_METRICS metrics{};
        check(value.text->GetMetrics(&metrics),"UI glyph advance");return metrics.widthIncludingTrailingWhitespace;
    }
    bitmap rasterize(const std::wstring& text,unsigned pixels,bool bold) {
        const auto value=shape(text,pixels,bold);
        ptr<IDWriteBitmapRenderTarget> target;check(interop_->CreateBitmapRenderTarget(nullptr,value.width,value.height,&target),"UI glyph bitmap");
        check(target->SetPixelsPerDip(1),"UI text pixel scale");
        const auto dc=target->GetMemoryDC();
        if(!PatBlt(dc,0,0,static_cast<int>(value.width),static_cast<int>(value.height),BLACKNESS))throw std::runtime_error("UI glyph bitmap clear failed");
        renderer drawing(target.Get(),rendering_.Get());check(value.text->Draw(nullptr,&drawing,value.x,value.y),"UI glyph rasterization");GdiFlush();
        DIBSECTION section{};
        if(GetObjectW(GetCurrentObject(dc,OBJ_BITMAP),sizeof(section),&section)!=static_cast<int>(sizeof(section))||!section.dsBm.bmBits||section.dsBm.bmBitsPixel!=32)throw std::runtime_error("UI glyph bitmap is not a 32-bit DIB");
        bitmap result{value.width,value.height,std::vector<unsigned char>(static_cast<size_t>(value.width)*value.height*4)};
        const auto* input=static_cast<const unsigned char*>(section.dsBm.bmBits);
        // GetMemoryDC explicitly guarantees a top-down 32-bit DIB. Do not
        // infer row order from GetObject's BITMAPINFO bookkeeping.
        // https://learn.microsoft.com/windows/win32/api/dwrite/nf-dwrite-idwritebitmaprendertarget-getmemorydc
        for(unsigned y=0;y<value.height;++y) {
            for(unsigned x=0;x<value.width;++x) {
                const auto i=(static_cast<size_t>(y)*value.width+x)*4;
                result.rgba[i]=result.rgba[i+1]=result.rgba[i+2]=255;
                result.rgba[i+3]=input[static_cast<size_t>(y)*section.dsBm.bmWidthBytes+x*4];
            }
        }
        return result;
    }
};
}
