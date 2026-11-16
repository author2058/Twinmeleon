#pragma once
#include <Windows.h>

namespace twinmeleon
{
struct system_cursor_visibility
{
    bool valid = false;
    DWORD flags = 0;
    HCURSOR image = nullptr;
    DWORD error = ERROR_SUCCESS;

    bool hidden() const noexcept
    {
        // Touch/pen suppression is deliberate and must not create an arrow.
        // SetCursor(nullptr) also removes the image without a ShowCursor count.
        return valid && !(flags & CURSOR_SUPPRESSED) &&
            (!(flags & CURSOR_SHOWING) || image == nullptr);
    }
};

inline system_cursor_visibility query_system_cursor_visibility() noexcept
{
    CURSORINFO info{};
    info.cbSize = sizeof(info);
    if (!GetCursorInfo(&info))
        return {false, 0, nullptr, GetLastError()};
    return {true, info.flags, info.hCursor, ERROR_SUCCESS};
}

class software_cursor_control
{
    struct set_system_image {void operator()(HCURSOR image) const noexcept {SetCursor(image);}};
    struct no_image_guard {void operator()(HCURSOR) const noexcept {}};
    template<class SetImage> void restore_image(const system_cursor_visibility& cursor,SetImage set_image) {
        // Retire only our own shape; a game or another overlay may have replaced it.
        if(native_image_ && cursor.valid && !cursor.hidden() && cursor.image==native_image_)set_image(native_previous_);
        native_image_=nullptr;
    }
public:
    template<class Query, class ReportError,class SetImage=set_system_image,class ImageGuard=no_image_guard>
    bool resolve(bool requested, bool interactive, Query query, ReportError report_error,HCURSOR desired_image=nullptr,SetImage set_image={},ImageGuard image_guard={})
    {
        if (!requested || !interactive) {
            image_guard(nullptr);
            if(native_image_ && interactive)restore_image(query(),set_image);
            else native_image_=nullptr;
            return false;
        }
        const auto cursor = query();
        if (!cursor.valid)
        {
            image_guard(nullptr);
            if (!failed_ || cursor.error != last_error_) report_error(cursor.error);
            failed_ = true;
            last_error_ = cursor.error;
            return false; // A failed query is not evidence of a hidden cursor.
        }
        failed_ = false;
        if(!desired_image || cursor.hidden())image_guard(nullptr);
        if(!cursor.hidden()) {
            if(desired_image) {
                if(!native_image_)native_previous_=cursor.image;
                native_image_=desired_image;image_guard(desired_image);if(cursor.image!=desired_image)set_image(desired_image);
            } else restore_image(cursor,set_image);
        }
        return cursor.hidden();
    }

private:
    bool failed_ = false;
    DWORD last_error_ = ERROR_SUCCESS;
    HCURSOR native_image_=nullptr,native_previous_=nullptr;
};
}
