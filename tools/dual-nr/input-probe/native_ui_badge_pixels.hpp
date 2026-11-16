#pragma once
#include <array>
#include "../../../src/ui/panel_text_rasterizer.hpp"
namespace input_probe {
constexpr unsigned badge_width=80, badge_height=96;
// Rasterize only when the cached GPU badge is created, using Windows' UI font.
// Keep the original texture size, cap height and outline without per-frame text work.
inline std::array<unsigned char,badge_width*badge_height*4> BadgePixels(unsigned lane, bool premultiplied=true,bool neutral=false) {
    twinmeleon::ui::panel_text_rasterizer font;
    const auto glyph=font.rasterize(lane?L"B":L"A",font.pixels_for_cap_height(63),false);
    unsigned left=glyph.width,top=glyph.height,right=0;
    for(unsigned y=0;y<glyph.height;++y)for(unsigned x=0;x<glyph.width;++x)
        if(glyph.rgba[(static_cast<size_t>(y)*glyph.width+x)*4+3]) {
            left=std::min(left,x);top=std::min(top,y);right=std::max(right,x+1);
        }
    if(left==glyph.width)throw std::runtime_error("Native panel badge has no visible system-font glyph");
    const int origin_x=(static_cast<int>(badge_width)-static_cast<int>(right-left))/2;
    const auto coverage=[&](int x,int y)->unsigned {
        x+=static_cast<int>(left)-origin_x;y+=static_cast<int>(top)-14;
        return x>=0 && y>=0 && x<static_cast<int>(glyph.width) && y<static_cast<int>(glyph.height)
            ?glyph.rgba[(static_cast<size_t>(y)*glyph.width+x)*4+3]:0;
    };
    std::array<unsigned char,badge_width*badge_height*4> pixels{};
    for (int y=0; y<static_cast<int>(badge_height); ++y) for (int x=0; x<static_cast<int>(badge_width); ++x) {
        const unsigned ink=coverage(x,y);
        unsigned outline=ink;
        for (int dy=-3; dy<=3; ++dy) for (int dx=-3; dx<=3; ++dx)
            if (dx*dx+dy*dy<=9)outline=std::max(outline,coverage(x+dx,y+dy));
        if (!outline) continue;
        auto* color=&pixels[(y*badge_width+x)*4];
        const unsigned alpha=(outline*(neutral?255:77)+127)/255; // Neutral glyphs are tinted by the UI draw.
        const unsigned rgb[2][3]={{100,220,255},{255,205,90}};
        for (unsigned channel=0; channel<3; ++channel) {
            const unsigned value=(ink*(neutral?255:rgb[lane][channel])+(outline-ink)*12)/outline;
            color[channel]=static_cast<unsigned char>(value*(premultiplied?alpha:255)/255);
        }
        color[3]=static_cast<unsigned char>(alpha);
    }
    return pixels;
}
}
