#pragma once
#include <imgui.h>
#include <array>

namespace twinmeleon::ui {
// Borrowed views of the last completed UI copy. The runtime owns their lifetime;
// this fixed batch never advances hosts or takes the source lifecycle lock.
struct native_ui_overlay {
    struct image {ImTextureID texture{};ImVec2 first{},last{};ImU32 color=0xffffffffU;};
    std::array<image,4> images{};
    unsigned count=0;
    void add(ImTextureID texture,ImVec2 first,ImVec2 last,ImU32 color=0xffffffffU) {
        IM_ASSERT(count<images.size());images[count++]={texture,first,last,color};
    }
    void draw(ImDrawList& draw,ImVec2 size) const {
        for(unsigned i=0;i<count;++i) {
            const auto& item=images[i];
            draw.AddImage(ImTextureRef(item.texture),{item.first.x*size.x,item.first.y*size.y},
                {item.last.x*size.x,item.last.y*size.y},{0,0},{1,1},item.color);
        }
    }
};
}
