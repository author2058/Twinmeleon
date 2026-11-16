#include "../src/ui/comparison_label_renderer.hpp"
#include <stdexcept>

void run_comparison_labels_gpu_tests()
{
    using Microsoft::WRL::ComPtr;
    using namespace twinmeleon;
    using namespace twinmeleon::ui;
    const auto require=[](bool value,const char* detail){if(!value)throw std::runtime_error(detail);};
    ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> context;
    require(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context)),"Label WARP device creation failed");
    d3d11_overlay_renderer executor;require(executor.initialize(device.Get()),"Label overlay executor initialization failed");
    comparison_label_renderer renderer;comparison_labels settings;
    settings.text_colors={{{1,1,1,0},{1,1,1,0}}};settings.background_colors={{{1,0,0,1},{0,0,1,1}}};settings.background_opacity=1;
    const std::array<std::string,2> text{"A","B"};
    for(const auto size:std::array<std::array<unsigned,2>,3>{{{640,360},{1280,720},{360,640}}}) {
        D3D11_TEXTURE2D_DESC desc{};desc.Width=size[0];desc.Height=size[1];desc.MipLevels=1;desc.ArraySize=1;desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.Usage=D3D11_USAGE_DEFAULT;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> texture;ComPtr<ID3D11RenderTargetView> target;
        require(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&texture)),"Label target creation failed");
        require(SUCCEEDED(device->CreateRenderTargetView(texture.Get(),nullptr,&target)),"Label target view failed");
        desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging;require(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&staging)),"Label test readback allocation failed");
        const auto read=[&](unsigned x,unsigned y) {
            // Test-only readback of a synthetic surface, never a game frame.
            context->CopyResource(staging.Get(),texture.Get());D3D11_MAPPED_SUBRESOURCE map{};
            require(SUCCEEDED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&map)),"Label test readback failed");
            std::array<unsigned,4> value{};const auto* rgba=static_cast<const unsigned char*>(map.pData)+y*map.RowPitch+x*4;
            for(unsigned channel=0;channel<4;++channel)value[channel]=rgba[channel];context->Unmap(staging.Get(),0);return value;
        };
        const float black[]{0,0,0,1};context->ClearRenderTargetView(target.Get(),black);
        require(renderer.render(device.Get(),context.Get(),target.Get(),size[0],size[1],executor,settings,text,display_mode::wipe,0.5F,false),"Label Wipe render failed");
        const auto margin=static_cast<unsigned>(size[1]*0.05F);
        auto pixel=read(margin+1,margin+1);require(pixel[0]>250 && pixel[2]<3,"Left label background/placement is wrong");
        pixel=read(size[0]-margin-2,margin+1);require(pixel[2]>250 && pixel[0]<3,"Right label background/placement is wrong");
        pixel=read(size[0]/2,size[1]/2);require(pixel[0]<3 && pixel[2]<3,"Label draw changed unrelated scene pixels");
        context->ClearRenderTargetView(target.Get(),black);
        require(renderer.render(device.Get(),context.Get(),target.Get(),size[0],size[1],executor,settings,text,display_mode::full_b,0.5F,true),"Audience Full B label render failed");
        pixel=read(margin+1,margin+1);require(pixel[2]>250 && pixel[0]<3,"Full B did not draw only B at the single-frame anchor");
        pixel=read(size[0]-margin-2,margin+1);require(pixel[0]<3 && pixel[2]<3,"Full B retained a second label");
        context->ClearRenderTargetView(target.Get(),black);
        settings.alignment[0].horizontal=label_alignment::close_to_split;
        require(renderer.render(device.Get(),context.Get(),target.Get(),size[0],size[1],executor,settings,text,display_mode::wipe,0.25F,false),"Near-divider labels render failed");
        pixel=read(size[0]/4+margin+1,margin+1);require(pixel[2]>250,"Right near-divider label is not synchronized with the split");
        settings.alignment[0].horizontal=label_alignment::away_from_split;
        context->ClearRenderTargetView(target.Get(),black);settings.background_opacity=0.5F;settings.font_family="Arial";
        require(renderer.render(device.Get(),context.Get(),target.Get(),size[0],size[1],executor,settings,text,display_mode::full_a,0.5F,false),"Alpha/font change label render failed");
        pixel=read(margin+1,margin+1);require(pixel[0]>=127 && pixel[0]<=129 && pixel[2]<3,"Label background alpha did not blend correctly");
        settings.background_opacity=1;settings.font_family=comparison_labels::system_default_font;
        if(size[0]==1280) {
            // A failed audience B must remain visible with ordinary labels off;
            // the matching player frame still renders no warning/forced label.
            comparison_label_notice notice{false,false,{lane_output_state::ready,lane_output_state::error},"Press F7 for details"};
            context->ClearRenderTargetView(target.Get(),black);
            require(renderer.render(device.Get(),context.Get(),target.Get(),size[0],size[1],executor,settings,text,display_mode::wipe,0.5F,true,nullptr,&notice),"Forced fallback label render failed");
            pixel=read(margin+1,margin+1);require(pixel[0]<3 && pixel[2]<3,"Hidden regular A label was forced on by B's failure");
            pixel=read(size[0]-margin-2,margin+1);require(pixel[2]>250,"Unavailable B lost its original label box");
            panel_text_rasterizer metrics;
            const auto caption=metrics.rasterize(L"B",metrics.pixels_for_line_height(size[1]*settings.font_height),false);
            const auto title=metrics.rasterize(L"Error",16,false),hint=metrics.rasterize(L"Press F7 for details",14,false);
            const float padding=size[1]*settings.font_height*settings.padding;
            const auto content_width=std::max({caption.width,title.width,hint.width});
            const auto left=static_cast<unsigned>(std::round(size[0]-margin-content_width-padding));
            const auto title_top=static_cast<unsigned>(std::round(margin+padding+caption.height));
            const auto hint_top=title_top+title.height;
            const auto blue=[&](unsigned x,unsigned y,const char* detail){const auto p=read(x,y);require(p[0]<3&&p[2]>250,detail);};
            const auto black_pixel=[&](unsigned x,unsigned y,const char* detail){const auto p=read(x,y);require(p[0]<3&&p[1]<3&&p[2]<3,detail);};
            blue(static_cast<unsigned>(std::round(left-padding)),margin,"Outer label acquired an unwanted border");
            black_pixel(left+content_width-1,title_top+title.height-1,"Right-aligned unavailable row has no own black text box");
            blue(left+content_width-title.width-1,title_top+title.height/2,"Unavailable black box is not right-aligned within the label");
            black_pixel(left+hint.width-1,hint_top+hint.height-1,"Shortcut hint has no own black text box");
            blue(left+content_width+1,hint_top+hint.height/2,"Shared outer padding lost the configured label background");
            blue(left+1,hint_top+hint.height+static_cast<unsigned>(padding/2),"Bottom padding does not enclose all three text boxes");
            context->CopyResource(staging.Get(),texture.Get());D3D11_MAPPED_SUBRESOURCE map{};
            require(SUCCEEDED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&map)),"Warning test readback failed");
            unsigned red=0,yellow=0;
            for(unsigned y=margin+static_cast<unsigned>(size[1]*settings.font_height);y<margin+150;++y)
                for(unsigned x=size[0]/2;x<size[0]-margin;++x) {
                    const auto* p=static_cast<const unsigned char*>(map.pData)+y*map.RowPitch+x*4;
                    red+=p[0]>200 && p[1]<130 && p[2]<150;
                    yellow+=p[0]>200 && p[1]>150 && p[2]<100;
                }
            context->Unmap(staging.Get(),0);
            require(red>10 && yellow>10,"Error title or panel-shortcut hint was not drawn");
            notice.states={lane_output_state::ready,lane_output_state::ready};
            context->ClearRenderTargetView(target.Get(),black);
            require(renderer.render(device.Get(),context.Get(),target.Get(),size[0],size[1],executor,settings,text,display_mode::wipe,0.5F,false,nullptr,&notice),"Independent player label render failed");
            pixel=read(size[0]-margin-2,margin+1);require(pixel[2]<3,"Audience warning leaked into the player label state");
            // A can be starting while B has failed. Both preserve their lane
            // caption; only the failed lane has a panel-shortcut row.
            notice.states={lane_output_state::starting,lane_output_state::error};
            context->ClearRenderTargetView(target.Get(),black);
            require(renderer.render(device.Get(),context.Get(),target.Get(),size[0],size[1],executor,settings,text,display_mode::wipe,0.5F,false,nullptr,&notice),"Mixed starting/unavailable label render failed");
            pixel=read(margin+1,margin+1);require(pixel[0]>250&&pixel[2]<3,"Starting A lost its lane label background");
            pixel=read(size[0]-margin-2,margin+1);require(pixel[2]>250,"Unavailable B disappeared while A was starting");
            const auto starting=metrics.rasterize(L"Starting",16,false);
            const auto caption_a=metrics.rasterize(L"A",metrics.pixels_for_line_height(size[1]*settings.font_height),false);
            const auto start_left=static_cast<unsigned>(std::round(margin+padding));
            const auto start_top=static_cast<unsigned>(std::round(margin+padding+caption_a.height));
            black_pixel(start_left+starting.width-1,start_top+starting.height-1,"Starting row has no own black text box");
            const auto start_bottom=static_cast<unsigned>(std::round(margin+caption_a.height+starting.height+padding*2));
            pixel=read(margin+1,start_bottom-2);require(pixel[0]>250&&pixel[2]<3,"Starting label lost its bottom padding");
            black_pixel(margin+1,start_bottom+2,"Starting label retained the unavailable hint row's height");
            context->CopyResource(staging.Get(),texture.Get());
            require(SUCCEEDED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&map)),"Starting text readback failed");
            unsigned gray=0;yellow=0;
            for(unsigned y=margin;y<margin+150;++y)for(unsigned x=margin;x<size[0]/2;++x) {
                const auto* p=static_cast<const unsigned char*>(map.pData)+y*map.RowPitch+x*4;
                yellow+=p[0]>200&&p[1]>150&&p[2]<100;
                gray+=p[0]>120&&p[0]<200&&p[1]>140&&p[1]<210&&p[2]>160;
            }
            context->Unmap(staging.Get(),0);
            require(yellow>10&&gray==0,"Starting label must show yellow status without a gray shortcut hint");
        }
    }
    // Rendering twice uses the same executor but independent scene and label caches.
    // Normal application state must remain isolated after both calls.
    ComPtr<ID3D11RenderTargetView> bound;context->OMGetRenderTargets(1,&bound,nullptr);
    require(bound==nullptr,"Label executor leaked its render-target state");
}
