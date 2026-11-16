#pragma once
#include <Windows.h>
#include <windowsx.h>

namespace twinmeleon {
// A renderer may be a child of the window that owns keyboard focus. Keep the
// scope on this root tree; unrelated windows in the same process stay outside.
inline bool same_input_window_tree(HWND rendering,HWND target) noexcept {
    if(!rendering || !target)return false;
    const HWND root=GetAncestor(rendering,GA_ROOT);
    return root && root==GetAncestor(target,GA_ROOT);
}
inline LPARAM rendering_mouse_coordinates(HWND target,HWND rendering,UINT message,LPARAM position) noexcept {
    if(target==rendering || message<WM_MOUSEFIRST || message>WM_MOUSELAST ||
       message==WM_MOUSEWHEEL || message==WM_MOUSEHWHEEL)return position;
    POINT point{GET_X_LPARAM(position),GET_Y_LPARAM(position)};
    MapWindowPoints(target,rendering,&point,1);
    return MAKELPARAM(point.x,point.y);
}
}
