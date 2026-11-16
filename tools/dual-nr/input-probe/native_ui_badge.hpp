#pragma once
#include <array>
#include <algorithm>
#include <nvrhi/nvrhi.h>
#include "native_ui_badge_pixels.hpp"

namespace input_probe {
inline nvrhi::TextureHandle CreateBadge(nvrhi::IDevice* device,nvrhi::ICommandList* list,unsigned lane) {
    nvrhi::TextureDesc desc;
    desc.width=badge_width; desc.height=badge_height; desc.format=nvrhi::Format::RGBA8_UNORM;
    desc.initialState=nvrhi::ResourceStates::Common; desc.keepInitialState=true;
    desc.debugName=lane==0?"Native panel A badge":"Native panel B badge";
    auto texture=device->createTexture(desc);
    if (!texture) return nullptr;
    const auto pixels=BadgePixels(lane);
    list->writeTexture(texture,0,0,pixels.data(),badge_width*4);
    return texture;
}
}
