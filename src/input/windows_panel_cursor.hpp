#pragma once
#include <Windows.h>
#include <string>

namespace twinmeleon
{
bool initialize_panel_cursor_control(std::string &error);

class panel_cursor_ownership
{
public:
    panel_cursor_ownership() = default;
    panel_cursor_ownership(const panel_cursor_ownership &) = delete;
    panel_cursor_ownership &operator=(const panel_cursor_ownership &) = delete;
    ~panel_cursor_ownership();
    void update(HWND window, bool visible);
    void request_image(HCURSOR image);
    void reset();

private:
    HWND window_ = nullptr;
    HCURSOR image_=nullptr;
};
}
