#pragma once
#include <Windows.h>
#include <imm.h>
#include <algorithm>
#include <cmath>

#pragma comment(lib,"imm32.lib")

namespace twinmeleon::ui {
struct panel_ime_position {
    COMPOSITIONFORM composition{};
    CANDIDATEFORM candidate{};
};
inline panel_ime_position make_panel_ime_position(float x,float y,float line_height,float display_width,float display_height,LONG client_width,LONG client_height) {
    const float sx=static_cast<float>(client_width)/display_width,sy=static_cast<float>(client_height)/display_height;
    const POINT caret{std::clamp(static_cast<LONG>(std::lround(x*sx)),0L,std::max(0L,client_width-1)),
        std::clamp(static_cast<LONG>(std::lround(y*sy)),0L,std::max(0L,client_height-1))};
    panel_ime_position result;
    result.composition.dwStyle=CFS_FORCE_POSITION;result.composition.ptCurrentPos=caret;
    result.candidate.dwStyle=CFS_EXCLUDE;result.candidate.ptCurrentPos=caret;
    result.candidate.rcArea={caret.x,caret.y,caret.x+1,caret.y+std::max(1L,static_cast<LONG>(std::lround(line_height*sy)))};
    return result;
}
inline void position_panel_ime(HWND window,float x,float y,float line_height,float display_width,float display_height) {
    RECT client{};
    if(!window || display_width<=0 || display_height<=0 || !GetClientRect(window,&client))return;
    if(client.right<=client.left || client.bottom<=client.top)return;
    // ReShade disables ImGui's default Win32 IME handler. Publish only this
    // active field's actual custom caret, without replacing shared callbacks.
    if(const HIMC context=ImmGetContext(window)) {
        auto position=make_panel_ime_position(x,y,line_height,display_width,display_height,client.right-client.left,client.bottom-client.top);
        ImmSetCompositionWindow(context,&position.composition);
        ImmSetCandidateWindow(context,&position.candidate);
        ImmReleaseContext(window,context);
    }
}
}
