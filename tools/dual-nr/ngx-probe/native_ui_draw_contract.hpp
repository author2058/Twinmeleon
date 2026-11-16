#pragma once
#include <cstdint>

namespace ngx_ui {
// Public draw-state evidence, independent of plugin, shader, API object identity,
// draw ordinal and menu contents. This describes textured 2D alpha UI; it does
// not claim that every possible overlay renderer implements this contract.
struct DrawContract {
    bool alpha_blend=false,alpha_union=false,depth=false,stencil=false,triangles=false;
    std::uint32_t targets=0,vector2_attributes=0,color_attributes=0;
    constexpr bool Overlay() const noexcept {
        return alpha_blend && alpha_union && !depth && !stencil && triangles && targets==1
            && vector2_attributes>=2 && color_attributes!=0;
    }
};
}
