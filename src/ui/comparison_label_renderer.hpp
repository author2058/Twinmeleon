#pragma once
#include "comparison_labels.hpp"
#include "comparison_output_status.hpp"
#include "panel_text_rasterizer.hpp"
#include "../compositor/d3d11_overlay_renderer.hpp"
#include "panel_palette.hpp"

namespace twinmeleon::ui {
// Labels are final-surface content, never inserted into either captured scene.
// Both graphics APIs use the product's existing D3D11/On12 overlay executor.
class comparison_label_renderer {
    struct glyph_image {
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
        std::string text,font;unsigned pixels{},width{},height{},style{};
    };
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> white_;
    std::array<glyph_image,12> images_;
    panel_text_rasterizer font_,ui_font_;
    static std::wstring wide(const std::string& text) {
        const auto size=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),nullptr,0);
        if(!size && !text.empty())throw std::runtime_error("Comparison label text is not UTF-8");
        std::wstring result(size,L'\0');MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),result.data(),size);return result;
    }
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> upload(unsigned width,unsigned height,const void* pixels) {
        D3D11_TEXTURE2D_DESC desc{};desc.Width=width;desc.Height=height;desc.MipLevels=1;desc.ArraySize=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.SampleDesc.Count=1;desc.Usage=D3D11_USAGE_IMMUTABLE;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data{pixels,width*4,0};Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        auto result=device_->CreateTexture2D(&desc,&data,&texture);if(FAILED(result))throw std::runtime_error("Comparison label texture HRESULT="+std::to_string(static_cast<unsigned>(result)));
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;result=device_->CreateShaderResourceView(texture.Get(),nullptr,&view);
        if(FAILED(result))throw std::runtime_error("Comparison label view HRESULT="+std::to_string(static_cast<unsigned>(result)));
        return view;
    }
public:
    bool render(ID3D11Device* device,ID3D11DeviceContext* context,ID3D11RenderTargetView* target,
        unsigned width,unsigned height,twinmeleon::d3d11_overlay_renderer& executor,
        const comparison_labels& settings,const std::array<std::string,2>& captions,display_mode mode,float wipe,bool audience,
        const layout_animation_frame* animation=nullptr,const comparison_label_notice* notice=nullptr) {
        if(!width || !height)return false;
        if(device_.Get()!=device) {images_={};white_.Reset();device_=device;}
        if(!white_){const std::uint32_t white=0xffffffff;white_=upload(1,1,&white);}
        font_.set_family(settings.font_family==comparison_labels::system_default_font?std::wstring{}:wide(settings.font_family),settings.font_bold,settings.font_italic);
        const unsigned style=(settings.font_bold?1U:0U)|(settings.font_italic?2U:0U);
        const auto pixels=font_.pixels_for_line_height(height*settings.font_height);
        const float padding=height*settings.font_height*settings.padding;
        const auto statuses=notice?notice->status_mask():0u;
        const auto cache=[&](unsigned index,panel_text_rasterizer& font,const std::string& text,
            const std::string& family,unsigned size,unsigned style) -> const glyph_image& {
            auto& image=images_[index];
            if(image.text!=text || image.font!=family || image.pixels!=size || image.style!=style || !image.view) {
                const auto bitmap=font.rasterize(wide(text),size,false);
                auto view=upload(bitmap.width,bitmap.height,bitmap.rgba.data());
                image={std::move(view),text,family,size,bitmap.width,bitmap.height,style};
            }
            return image;
        };
        std::array<std::array<float,2>,2> sizes{};
        for(unsigned side=0;side<2;++side) {
            if(captions[side].empty() || (notice && !notice->show_regular && !(statuses&(1u<<side))))continue;
            const auto base=(audience?6u:0u)+side*3;
            const auto& image=cache(base,font_,captions[side],settings.font_family,pixels,style);
            sizes[side]={static_cast<float>(image.width),static_cast<float>(image.height)};
            if(statuses&(1u<<side)) {
                const auto& title=cache(base+1,ui_font_,notice->title_for(side),comparison_labels::system_default_font,16,0);
                sizes[side][0]=std::max(sizes[side][0],static_cast<float>(title.width));
                sizes[side][1]+=title.height;
                if(notice->has_hint(side)) {
                    const auto& hint=cache(base+2,ui_font_,notice->hint,comparison_labels::system_default_font,14,0);
                    sizes[side][0]=std::max(sizes[side][0],static_cast<float>(hint.width));
                    sizes[side][1]+=hint.height;
                }
            }
        }
        const auto positions=animation && animation->active?position_animated_labels(settings,*animation,static_cast<float>(width),static_cast<float>(height),sizes)
            :position_labels(settings,mode,wipe,static_cast<float>(width),static_cast<float>(height),sizes);
        std::array<ImDrawVert,48> vertices;std::array<ImDrawIdx,72> indices;std::array<ImDrawCmd,12> commands;unsigned quads=0;
        const auto quad=[&](ID3D11ShaderResourceView* texture,label_rect box,label_rect clip,ImU32 color) {
            const auto vertex=quads*4,index=quads*6;
            const float left=std::round(box.x),top=std::round(box.y),right=std::round(box.x+box.width),bottom=std::round(box.y+box.height);
            vertices[vertex]={{left,top},{0,0},color};vertices[vertex+1]={{right,top},{1,0},color};
            vertices[vertex+2]={{right,bottom},{1,1},color};vertices[vertex+3]={{left,bottom},{0,1},color};
            for(unsigned i=0;i<6;++i)indices[index+i]=static_cast<ImDrawIdx>(vertex+std::array<unsigned,6>{0,1,2,0,2,3}[i]);
            auto& command=commands[quads++];command.ClipRect={clip.x,clip.y,clip.x+clip.width,clip.y+clip.height};
            command.TexRef=ImTextureRef(reinterpret_cast<ImTextureID>(texture));command.IdxOffset=index;command.ElemCount=6;
        };
        for(unsigned side=0;side<2;++side) {
            if(!positions[side].visible || captions[side].empty() || (notice && !notice->show_regular && !(statuses&(1u<<side))))continue;
            const auto& position=positions[side];const auto& box=position.bounds;const auto& clip=position.clip;
            const auto base=(audience?6u:0u)+side*3;const auto& image=images_[base];
            const auto color=[](const auto& rgba){ImU32 value=0;for(unsigned channel=0;channel<4;++channel)value|=static_cast<ImU32>(std::clamp(rgba[channel],0.0F,1.0F)*255+0.5F)<<(channel*8);return value;};
            auto background=settings.background_colors[side];background[3]=settings.background_opacity;
            quad(white_.Get(),box,clip,color(background));
            quad(image.view.Get(),position_label_line(position,padding,0,static_cast<float>(image.width),static_cast<float>(image.height)),clip,color(settings.text_colors[side]));
            if(statuses&(1u<<side)) {
                const auto& title=images_[base+1];
                const auto title_box=position_label_line(position,padding,static_cast<float>(image.height),static_cast<float>(title.width),static_cast<float>(title.height));
                quad(white_.Get(),title_box,clip,IM_COL32(0,0,0,255));
                quad(title.view.Get(),title_box,clip,notice->states[side]==lane_output_state::error?IM_COL32(239,95,104,255):warning_text_color());
                if(notice->has_hint(side)) {
                    const auto& hint=images_[base+2];
                    const auto hint_box=position_label_line(position,padding,static_cast<float>(image.height+title.height),static_cast<float>(hint.width),static_cast<float>(hint.height));
                    quad(white_.Get(),hint_box,clip,IM_COL32(0,0,0,255));
                    quad(hint.view.Get(),hint_box,clip,warning_text_color());
                }
            }
        }
        const overlay_mesh mesh{{vertices.data(),quads*4},{indices.data(),quads*6},{commands.data(),quads}};
        return executor.render_meshes(context,target,width,height,{&mesh,1},ImVec2(static_cast<float>(width),static_cast<float>(height)));
    }
};
} // namespace twinmeleon::ui
