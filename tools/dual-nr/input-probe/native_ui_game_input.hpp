#pragma once
#include "native_ui_contract.hpp"
#include "../diagnostic_logging.hpp"
#include <windowsx.h>
#include <ostream>
#include <mutex>
#include "../../../src/input/cursor_focus_diagnostics.hpp"
#include "../../../src/input/window_input_scope.hpp"
#include "../../../src/input/lane_keyboard_route.hpp"

namespace input_probe {
constexpr UINT game_native_input_message = WM_APP + 0x481;
constexpr UINT game_native_hook_message = WM_APP + 0x482;
struct NativeGameInput {
    std::recursive_mutex mutex;
    std::optional<NativeUiInput> source_view;
    NativeUiInput* source = nullptr;
    unsigned* top = nullptr;
    HWND window = nullptr;
    WNDPROC original = nullptr;
    HHOOK message_hook = nullptr;
    std::ostream* log = nullptr;
    void (*failure)(const char*) = nullptr;
    void (*closing)() = nullptr;
    NativeUiHitResult (*hit_test)(POINT) = nullptr;
    bool foreground = false, exercise = false, diagnostic_message = false;
    bool (*local_panel_input)(UINT,WPARAM,LPARAM)=nullptr;
    bool (*lane_available)(unsigned)=nullptr;
    bool (*panel_open)(unsigned)=nullptr;
    bool (*overlay_ready)(unsigned)=nullptr;
    bool PanelOpen(unsigned lane) const {return panel_open?panel_open(lane):source->outputs[lane].ui_open!=0;}
    int owner = -1;
    int mouse_owner = -1;
    int manual_mouse_lane = -1;
    unsigned manual_mouse_button = 0;
    twinmeleon::lane_keyboard_route keyboard;
    UINT queued_mouse_message = 0;
    WPARAM queued_mouse_wparam = 0;
    LPARAM queued_mouse_lparam = 0;
    bool queued_mouse_blocked = false;
    bool game_keys[256]{};
    bool notified_key_releases[256]{};
    unsigned notified_button_releases = 0;
    unsigned forwarded_buttons = 0, game_buttons = 0;
    HWND helper_windows[2]{};
    UINT64 diagnostic_queued = 0, diagnostic_dispatched = 0, diagnostic_sent = 0, diagnostic_callbacks = 0;
    UINT diagnostic_queue_message = 0;
    WPARAM diagnostic_queue_removed = 0;
    ULONGLONG diagnostic_tick = 0;
    static NativeGameInput* instance;
    bool ManualMouse(unsigned lane) const {
        return manual_mouse_lane==static_cast<int>(lane) && (!overlay_ready || overlay_ready(lane));
    }
    int MouseRecipient() const {
        if(forwarded_buttons)return mouse_owner;
        return manual_mouse_lane>=0 && ManualMouse(static_cast<unsigned>(manual_mouse_lane))?manual_mouse_lane:owner;
    }
    void Front(unsigned lane,bool manual) {
        std::scoped_lock lock(mutex);
        ClearManualMouse();
        *top=lane;manual_mouse_lane=manual?static_cast<int>(lane):-1;
        Ownership(!manual);
        if(manual)*log<<"native_ui_manual_front lane="<<lane<<" mouse_only=1"<<std::endl;
    }
    void ClearManualMouse() {
        std::scoped_lock lock(mutex);
        const auto lane=manual_mouse_lane;
        manual_mouse_lane=-1;manual_mouse_button=0;
        if(source && lane>=0)InterlockedExchange(&source->outputs[lane].ui_manual_mouse,0);
    }
    void RetireManualMouse(unsigned lane) {
        std::scoped_lock lock(mutex);
        if(manual_mouse_lane==static_cast<int>(lane)) {
            if(forwarded_buttons && mouse_owner==static_cast<int>(lane))Release();
            else ClearManualMouse();
        }
        if(source)InterlockedExchange(&source->outputs[lane].ui_manual_mouse,0);
    }
    void FinishManualClick(unsigned button,bool down) {
        if(!down && button && manual_mouse_button==button)ClearManualMouse();
    }
    int PanelAt(POINT point) {
        unsigned candidates=0;
        for (unsigned lane=0; lane<2; ++lane) {
            // Corners discover an open layer, not every interactive pixel. A
            // panel can cover another panel's corner without covering its body.
            if (PanelOpen(lane) || ManualMouse(lane)) candidates|=1u<<lane;
        }
        if (!candidates || !hit_test) return -1;
        const auto result=hit_test(point);
        const auto hits=candidates & result.pixels;
        // Software cursors are rendered into the same transparent UI layer.
        // Their tip can hit the old front lane over a different real panel.
        // Prefer positive surface support only when it exists. This is not an
        // eligibility gate: isolated controls, edges and covered corners still
        // use exact alpha when neither hit has interior support. Equal support
        // retains drawing order; an already captured drag never reaches here.
        const auto interiors=hits & result.interior;
        const auto preferred=interiors?interiors:hits;
        if (preferred & (1u<<*top)) return static_cast<int>(*top);
        if (preferred & (1u<<(1-*top))) return static_cast<int>(1-*top);
        return -1;
    }

    void ReleaseGameMessage(UINT message, WPARAM wparam, LPARAM lparam, unsigned button = 0) {
        if (GetWindowThreadProcessId(window, nullptr) == GetCurrentThreadId()) {
            CallWindowProcW(original, window, message, wparam, lparam);
            return;
        }
        // A render callback is not the game's HWND thread. Notify USER32
        // without waiting while the renderer owns our routing mutex. Use real
        // release messages so they also remain valid after subclass retirement.
        if (button) notified_button_releases |= button;
        else notified_key_releases[wparam] = true;
        if (!SendNotifyMessageW(window, message, wparam, lparam)) {
            if (button) notified_button_releases &= ~button;
            else notified_key_releases[wparam] = false;
            throw std::runtime_error("Native game input release notification failed: " + std::to_string(GetLastError()));
        }
    }
    bool TakeNotifiedRelease(UINT message, WPARAM wparam) {
        if (!(InSendMessageEx(nullptr) & ISMEX_NOTIFY)) return false;
        std::scoped_lock lock(mutex);
        if (message == WM_KEYUP && wparam < 256 && notified_key_releases[wparam]) {
            notified_key_releases[wparam] = false;
            return true;
        }
        const unsigned button = message == WM_LBUTTONUP ? 1u : message == WM_RBUTTONUP ? 2u :
            message == WM_MBUTTONUP ? 4u : message == WM_XBUTTONUP ? 8u << static_cast<unsigned>(HIWORD(wparam) == XBUTTON2) : 0u;
        if (!(notified_button_releases & button)) return false;
        notified_button_releases &= ~button;
        return true;
    }
    void Release() {
        std::scoped_lock lock(mutex);
        ClearManualMouse();
        keyboard.clear();
        for (unsigned key = 0; key < 256; ++key) if (game_keys[key]) {
            game_keys[key] = false;
            ReleaseGameMessage(WM_KEYUP, key, static_cast<LPARAM>(0xc0000001));
        }
        const UINT releases[] = {WM_LBUTTONUP, WM_RBUTTONUP, WM_MBUTTONUP, WM_XBUTTONUP, WM_XBUTTONUP};
        const auto released_buttons = game_buttons;
        game_buttons = 0;
        for (unsigned bit = 0; bit < 5; ++bit) if (released_buttons & (1u << bit))
            ReleaseGameMessage(releases[bit], bit >= 3 ? MAKEWPARAM(0, bit == 3 ? XBUTTON1 : XBUTTON2) : 0, 0, 1u << bit);
        forwarded_buttons = 0;
        mouse_owner = -1;
        queued_mouse_message = 0;
        // Clear our state first: ReleaseCapture synchronously sends CAPTURECHANGED.
        if (GetCapture() == window) ReleaseCapture();
        for (auto& slot : source->outputs) InterlockedIncrement(&slot.ui_epoch);
        *log << "native_game_input_release foreground=" << foreground << " owner=" << owner << std::endl;
    }
    void Ownership(bool force = false) {
        std::scoped_lock lock(mutex);
        int next = -1;
        if (foreground) {
            // Manual mouse selection must not grant keyboard capture to an unrecognized layer.
            if (forwarded_buttons && !(manual_mouse_lane==mouse_owner && !PanelOpen(static_cast<unsigned>(mouse_owner)))) next = mouse_owner;
            else if (PanelOpen(*top)) next = static_cast<int>(*top);
            else if (PanelOpen(1-*top)) next = static_cast<int>(1-*top);
        }
        // A visual owner change is not input cancellation. In particular, do
        // not invalidate an ordinary queued mouse-up before its host consumes it.
        if (force && (!foreground || !forwarded_buttons)) Release();
        owner = next;
        InterlockedExchange(&source->ui_foreground, foreground ? 1 : 0);
        const auto keyboard_mask=foreground?keyboard.focus_mask(owner):0U;
        for (unsigned lane = 0; lane < 2; ++lane) {
            InterlockedExchange(&source->outputs[lane].ui_interactive, owner == static_cast<int>(lane));
            InterlockedExchange(&source->outputs[lane].ui_manual_mouse,foreground && ManualMouse(lane));
            InterlockedExchange(&source->outputs[lane].ui_keyboard_interactive,(keyboard_mask&(1U<<lane))!=0);
        }
    }
    twinmeleon::lane_keyboard_target KeyboardTarget() {
        std::scoped_lock lock(mutex);return keyboard.requested();
    }
    void KeyboardTarget(twinmeleon::lane_keyboard_target target) {
        std::scoped_lock lock(mutex);if(keyboard.requested()==target)return;keyboard.select(target);if(source)Ownership();
    }
    unsigned KeyboardAvailable() const {
        unsigned mask=0;
        for(unsigned lane=0;lane<2;++lane)if((!lane_available || lane_available(lane)) && source->outputs[lane].ui_hwnd)mask|=1U<<lane;
        return mask;
    }
    void PostKeyboard(UINT message,WPARAM key,LPARAM parameters) {
        const bool down=message==WM_KEYDOWN || message==WM_SYSKEYDOWN;
        unsigned modifiers=0;
        // Read message-time modifiers only on a fresh candidate key-down;
        // modifiers may already be held when focus or the input route attaches.
        if(down && keyboard.needs_shortcut_modifiers(static_cast<unsigned>(key)))
            modifiers=((GetKeyState(VK_CONTROL)&0x8000)?1U:0U)|((GetKeyState(VK_MENU)&0x8000)?2U:0U)|((GetKeyState(VK_SHIFT)&0x8000)?4U:0U);
        const auto scan=(static_cast<unsigned>(parameters)>>16)&0x1ffU;
        const auto mask=down?keyboard.down(static_cast<unsigned>(key),KeyboardAvailable(),modifiers,scan):keyboard.up(static_cast<unsigned>(key));
        for(unsigned lane=0;lane<2;++lane)if(mask&(1U<<lane))Post(lane,message,key,parameters);
        Ownership();
        if(twmn_diagnostics::Detailed())twmn_diagnostics::Record(*log)<<"native_game_key message="<<message<<" key="<<key<<" recipients="<<mask<<std::endl;
    }
    bool KeyboardCaptured(WPARAM key,bool character=false) const {
        const auto mask=keyboard.focus_mask(owner);
        for(unsigned lane=0;lane<2;++lane)if((mask&(1U<<lane)) && source->outputs[lane].ui_open &&
            (source->outputs[lane].ui_keyboard || (!character && key==VK_ESCAPE)) && (character || key!=VK_F7))return true;
        return false;
    }
    void Foreground(bool value) {
        std::scoped_lock lock(mutex);
        if (foreground != value) { foreground = value; Ownership(true); }
    }
    void RefreshForeground() {
        std::scoped_lock lock(mutex);
        if (!exercise) Foreground(GetAncestor(GetForegroundWindow(), GA_ROOT) == GetAncestor(window, GA_ROOT));
        Ownership();
        if(twinmeleon::logging::Enabled(twinmeleon::logging::Level::debug)) {
            const auto now=GetTickCount64();
            if(now-diagnostic_tick>=1000) {
                diagnostic_tick=now;
                twinmeleon::logging::Checkpoint(twinmeleon::logging::Level::debug,
                    "{\"event\":\"native_input_route_state\",\"window\":"+std::to_string(reinterpret_cast<uintptr_t>(window))+
                    ",\"foreground\":"+std::to_string(foreground)+",\"queue_hook\":"+std::to_string(message_hook!=nullptr)+
                    ",\"procedure_current\":"+std::to_string(reinterpret_cast<WNDPROC>(GetWindowLongPtrW(window,GWLP_WNDPROC))==&Procedure)+
                    ",\"queued\":"+std::to_string(diagnostic_queued)+",\"dispatched\":"+std::to_string(diagnostic_dispatched)+
                    ",\"sent\":"+std::to_string(diagnostic_sent)+",\"callbacks\":"+std::to_string(diagnostic_callbacks)+
                    ",\"queue_message\":"+std::to_string(diagnostic_queue_message)+",\"queue_removed\":"+std::to_string(diagnostic_queue_removed)+"}");
            }
        }
    }
    void FinishExercise() {
        std::scoped_lock lock(mutex);
        if (!exercise) return;
        exercise = false;
        if (!window) return;
        foreground = GetAncestor(GetForegroundWindow(), GA_ROOT) == GetAncestor(window, GA_ROOT);
        // Retire synthetic capture/queued input before accepting physical
        // messages, even when logical and real foreground happen to agree.
        Release();
        Ownership();
        *log << "native_game_input_exercise_finished foreground=" << foreground << std::endl;
    }
    void Detach(bool destroying = false) {
        std::scoped_lock lock(mutex);
        if (!window) return;
        const auto old_window = window;
        if (!destroying && reinterpret_cast<WNDPROC>(GetWindowLongPtrW(window, GWLP_WNDPROC)) != &Procedure)
            throw std::runtime_error("Native input cannot detach beneath another window subclass");
        if(message_hook){if(!UnhookWindowsHookEx(message_hook))throw std::runtime_error("Native input message hook detach failed: "+std::to_string(GetLastError()));message_hook=nullptr;}
        foreground = false;
        Ownership(true); // Releases game state and invalidates queued helper input before HWND retirement.
        if (reinterpret_cast<WNDPROC>(GetWindowLongPtrW(window, GWLP_WNDPROC)) == &Procedure) {
            SetLastError(0);
            if (!SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(original)) && GetLastError())
                throw std::runtime_error("Native input game subclass restore failed: " + std::to_string(GetLastError()));
        }
        *log << "native_game_input_detached hwnd=" << reinterpret_cast<UINT64>(old_window)
             << " destroying=" << destroying << " input_sequence=" << source->input_sequence << std::endl;
        window = nullptr; original = nullptr; instance = nullptr;
        helper_windows[0]=helper_windows[1]=nullptr;
        source=nullptr; source_view.reset(); top=nullptr; owner=-1;
    }
    template<class Source> void Attach(Source& shared, unsigned& top_lane, HWND hwnd, std::ostream& output, void (*fail)(const char*), bool diagnostic) {
        std::scoped_lock lock(mutex);
        if (window == hwnd && window) return;
        if (!hwnd) throw std::runtime_error("Native input game HWND missing");
        if (window) Detach();
        source_view.emplace(shared); source = &*source_view; top = &top_lane; window = hwnd; log = &output; failure = fail; exercise = diagnostic;
        instance = this;
        SetLastError(0);
        original = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Procedure)));
        if (!original) throw std::runtime_error("Native input game subclass failed: " + std::to_string(GetLastError()));
        // Windows removes a hook when its installing thread exits. A game's
        // startup renderer may be temporary; install on the HWND owner instead.
        if(!PostMessageW(window,game_native_hook_message,0,0))throw std::runtime_error("Native input message hook request failed: "+std::to_string(GetLastError()));
        foreground = exercise || GetAncestor(GetForegroundWindow(), GA_ROOT) == GetAncestor(window, GA_ROOT);
        Ownership(true);
        RECT client{};
        if (!GetClientRect(window, &client)) throw std::runtime_error("Native game client readback failed");
        *log << "native_game_coordinates dpi=" << GetDpiForWindow(window) << " awareness=" << GetAwarenessFromDpiAwarenessContext(GetThreadDpiAwarenessContext())
             << " client=" << client.right << "x" << client.bottom << " surface=" << source->options.outputWidth << "x" << source->options.outputHeight << std::endl;
        *log << "native_game_input_attached hwnd=" << reinterpret_cast<UINT64>(window) << " diagnostic_focus=" << exercise
             << " input_sequence=" << source->input_sequence << std::endl;
        twinmeleon::logging::Checkpoint(twinmeleon::logging::Level::info,
            "{\"event\":\"native_input_window_scope\",\"render_window\":"+std::to_string(reinterpret_cast<uintptr_t>(window))+
            ",\"root_window\":"+std::to_string(reinterpret_cast<uintptr_t>(GetAncestor(window,GA_ROOT)))+
            ",\"window_thread\":"+std::to_string(GetWindowThreadProcessId(window,nullptr))+"}");
    }
    void Post(unsigned lane, UINT message, WPARAM wparam, LPARAM lparam) {
        if(lane_available && !lane_available(lane))return;
        auto& slot = source->outputs[lane];
        const auto hwnd = reinterpret_cast<HWND>(slot.ui_hwnd);
        if (!hwnd) return; // No private UI window before the helper publishes its first output.
        if (!helper_windows[lane]) {
            DWORD pid = 0;
            if (!GetWindowThreadProcessId(hwnd, &pid) || pid != slot.consumer_pid) throw std::runtime_error("Native input helper HWND identity mismatch");
            helper_windows[lane] = hwnd;
        } else if (helper_windows[lane] != hwnd) throw std::runtime_error("Native input helper window changed");
        const auto epoch = static_cast<unsigned>(InterlockedCompareExchange(&slot.ui_epoch, 0, 0));
        const auto packed_w = static_cast<WPARAM>((static_cast<UINT64>(epoch) << 32) | static_cast<unsigned>(wparam));
        const auto routed_message=message | (manual_mouse_lane==static_cast<int>(lane) && message>=WM_MOUSEFIRST && message<=WM_MOUSELAST?native_ui_manual_mouse_event:0u);
        const auto packed_l = static_cast<LPARAM>((static_cast<UINT64>(static_cast<unsigned>(lparam)) << 32) | routed_message);
        if (!PostMessageW(hwnd, game_native_input_message, packed_w, packed_l)) throw std::runtime_error("Native input forwarding PostMessage failed: " + std::to_string(GetLastError()));
    }
    LRESULT Handle(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam,bool queued=false) {
        twinmeleon::cursor_focus_diagnostics::message_scope trace(hwnd,message,wparam,lparam,queued);
        std::unique_lock lock(mutex);
        if(twinmeleon::logging::Enabled(twinmeleon::logging::Level::debug) &&
           ((message>=WM_KEYFIRST && message<=WM_KEYLAST) || (message>=WM_MOUSEFIRST && message<=WM_MOUSELAST))) {
            if(queued)++diagnostic_queued;else {++diagnostic_dispatched;if(InSendMessageEx(nullptr)!=ISMEX_NOSEND)++diagnostic_sent;}
        }
        // The game's procedure may wait for its render thread during WM_CLOSE.
        // Never keep our input/render lock across that external procedure.
        const auto forward = [&] { trace.route=queued?"queued_observe":"game_forward";if(queued)return LRESULT(0);const auto previous=original; lock.unlock(); return CallWindowProcW(previous, hwnd, message, wparam, lparam); };
        // Explicit software fixture owns its logical focus and input. Real OS
        // messages still reach the Sample, but cannot contaminate that fixture.
        // Ordinary runs use the real focus/messages below without this gate.
        if (exercise && !diagnostic_message) return forward();
        if (message == WM_ACTIVATEAPP) Foreground(wparam != 0);
        if (message == WM_KILLFOCUS) Foreground(false);
        if ((message == WM_CANCELMODE || (message == WM_CAPTURECHANGED && reinterpret_cast<HWND>(lparam) != window && (forwarded_buttons || manual_mouse_button))) && (forwarded_buttons || manual_mouse_lane>=0)) {
            Release(); Ownership();
        }
        if (!source || source->phase == ui_failed || source->input_sequence >= source->target_frames || !foreground)
            return forward();
        const bool key = message == WM_KEYDOWN || message == WM_KEYUP || message == WM_SYSKEYDOWN || message == WM_SYSKEYUP;
        const bool mouse = message >= WM_MOUSEFIRST && message <= WM_MOUSELAST;
        const bool deliver = queued || !message_hook || diagnostic_message;
        if(mouse && !deliver && queued_mouse_message==message && queued_mouse_wparam==wparam && queued_mouse_lparam==lparam) {
            const bool blocked=queued_mouse_blocked;
            queued_mouse_message=0;
            if(blocked){trace.route="queued_decision_blocked";return 0;}return forward();
        }
        const unsigned button = message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK || message == WM_LBUTTONUP ? 1u :
            (message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK || message == WM_RBUTTONUP ? 2u :
            (message == WM_MBUTTONDOWN || message == WM_MBUTTONDBLCLK || message == WM_MBUTTONUP ? 4u :
            (message == WM_XBUTTONDOWN || message == WM_XBUTTONDBLCLK || message == WM_XBUTTONUP ? 8u << static_cast<unsigned>(HIWORD(wparam) == XBUTTON2) : 0u)));
        const bool down = message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK || message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK || message == WM_MBUTTONDOWN || message == WM_MBUTTONDBLCLK || message == WM_XBUTTONDOWN || message == WM_XBUTTONDBLCLK;
        if(down && !forwarded_buttons && !game_buttons && manual_mouse_lane>=0 && !manual_mouse_button)manual_mouse_button=button;
        if(local_panel_input && !(mouse && (forwarded_buttons || game_buttons)) && local_panel_input(message,wparam,lparam)) {
            trace.route="local_panel";
            // Own controls receive their text/mouse input, while native hidden
            // menu shortcuts still receive the keyboard edges the user expects.
            if(key && (queued || !message_hook || diagnostic_message)) {
                PostKeyboard(message,wparam,lparam);
            }
            // ReShade already observes queued input for our panel. Its next
            // overlay frame may not have enabled game blocking yet, especially
            // on an activating click. Do not forward a panel-owned down now
            // and rely on a later frame to block its matching up.
            if(mouse) {
                FinishManualClick(button,down);
                if(queued) {
                    queued_mouse_message=message;queued_mouse_wparam=wparam;queued_mouse_lparam=lparam;queued_mouse_blocked=true;
                }
                trace.route=queued?"local_panel_queued_blocked":"local_panel_blocked";
                return 0;
            }
            const auto result=forward();trace.route=queued?"local_panel_queued":"local_panel_game_forward";return result;
        }
        const bool text = message == WM_CHAR || message == WM_SYSCHAR || message == WM_UNICHAR;
        bool blocked = false;
        if (key) {
            if(queued || !message_hook || diagnostic_message)PostKeyboard(message,wparam,lparam);
            blocked = KeyboardCaptured(wparam);
            if((message==WM_KEYUP || message==WM_SYSKEYUP) && wparam<256 && game_keys[wparam])blocked=false;
            if (!blocked && wparam < 256) game_keys[wparam] = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
        } else if (text) {
            const auto mask=keyboard.text(owner,KeyboardAvailable());
            if(deliver && !keyboard.suppress_text((static_cast<unsigned>(lparam)>>16)&0x1ffU))
                for(unsigned lane=0;lane<2;++lane)if(mask&(1U<<lane))Post(lane,message,wparam,lparam);
            blocked = KeyboardCaptured(wparam,true);
        } else if (mouse) {
            POINT point{GET_X_LPARAM(lparam),GET_Y_LPARAM(lparam)};
            if (message == WM_MOUSEWHEEL || message == WM_MOUSEHWHEEL) ScreenToClient(window, &point);
            RECT client{};
            if (!GetClientRect(window, &client) || client.right <= 0 || client.bottom <= 0) throw std::runtime_error("Native input game client dimensions missing");
            point.x = static_cast<LONG>(static_cast<long long>(point.x) * source->options.outputWidth / client.right);
            point.y = static_cast<LONG>(static_cast<long long>(point.y) * source->options.outputHeight / client.bottom);
            source->ui_pointer = point;
            int hit=-1;
            if (down && !forwarded_buttons && !game_buttons) {
                hit=PanelAt(point);
                if (hit>=0 && static_cast<unsigned>(hit)!=*top) {
                    Front(static_cast<unsigned>(hit),false);
                    *log << "native_ui_click_front lane=" << hit << " x=" << point.x << " y=" << point.y << std::endl;
                    // Establish the new owner's cursor before the button edge.
                    if(queued || !message_hook || diagnostic_message)Post(static_cast<unsigned>(hit),WM_MOUSEMOVE,0,MAKELPARAM(point.x,point.y));
                }
            }
            const int recipient = MouseRecipient();
            blocked = !game_buttons && recipient >= 0 && (forwarded_buttons != 0 || (down ? hit>=0 : source->outputs[recipient].ui_mouse!=0));
            if (recipient >= 0 && deliver && !game_buttons && (!button || blocked)) Post(static_cast<unsigned>(recipient), message, wparam, MAKELPARAM(point.x, point.y));
            // End the source grant after posting its release, without invalidating that queued edge.
            FinishManualClick(button,down);
            if (blocked && button) {
                if (down) { mouse_owner=recipient; forwarded_buttons |= button; SetCapture(window); }
                else {
                    forwarded_buttons &= ~button;
                    if (!forwarded_buttons) {
                        mouse_owner=-1;
                        if (GetCapture() == window) ReleaseCapture();
                        Ownership();
                    }
                }
            }
            if (!blocked && button) { if (down) game_buttons |= button; else game_buttons &= ~button; }
            if(queued) {
                queued_mouse_message=message;queued_mouse_wparam=wparam;queued_mouse_lparam=lparam;queued_mouse_blocked=blocked;
            }
        }
        if(blocked){trace.route="native_panel_blocked";return 0;}return forward();
    }

    // Route original queued input before ReShade can replace it with WM_NULL.
    // WndProc still filters game input; only this hook forwards queued events.
    static LRESULT CALLBACK QueuedMessages(int code,WPARAM removed,LPARAM value) {
        auto* input=instance;
        if(code>=0 && input && twinmeleon::logging::Enabled(twinmeleon::logging::Level::debug)) {
            std::scoped_lock lock(input->mutex);
            ++input->diagnostic_callbacks;
            input->diagnostic_queue_message=reinterpret_cast<const MSG*>(value)->message;
            input->diagnostic_queue_removed=removed;
        }
        // PeekMessage can preserve PM_NOYIELD / PM_QS_* in this mask. They
        // do not change whether the message has been removed from the queue.
        if(code>=0 && (removed&PM_REMOVE)!=0 && input) {
            const auto& message=*reinterpret_cast<const MSG*>(value);
            const bool key=message.message==WM_KEYDOWN||message.message==WM_KEYUP||message.message==WM_SYSKEYDOWN||message.message==WM_SYSKEYUP;
            const bool mouse=message.message>=WM_MOUSEFIRST&&message.message<=WM_MOUSELAST;
            const bool text=message.message==WM_CHAR||message.message==WM_SYSCHAR||message.message==WM_UNICHAR;
            if((key||mouse||text) && twinmeleon::same_input_window_tree(input->window,message.hwnd)) {
                try {
                    std::scoped_lock lock(input->mutex);input->RefreshForeground();
                    if(!input->exercise && input->source && input->foreground && input->source->phase!=ui_failed && input->source->input_sequence<input->source->target_frames) {
                        const auto position=twinmeleon::rendering_mouse_coordinates(message.hwnd,input->window,message.message,message.lParam);
                        input->Handle(message.hwnd,message.message,message.wParam,position,true);
                    }
                } catch(const std::runtime_error& error){input->failure(error.what());}
            }
        }
        return CallNextHookEx(nullptr,code,removed,value);
    }
    static LRESULT CALLBACK Procedure(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
        auto* input = instance;
        const auto previous = input->original;
        try {
            // These messages already belong to the game, regardless of the
            // newly selected panel owner. Do not broadcast or consume them.
            if (input->TakeNotifiedRelease(message, wparam))
                return CallWindowProcW(previous, hwnd, message, wparam, lparam);
            if(message==game_native_hook_message) {
                std::scoped_lock lock(input->mutex);
                if(!input->message_hook) {
                    const auto thread=GetWindowThreadProcessId(hwnd,nullptr);
                    if(thread!=GetCurrentThreadId())throw std::runtime_error("Native input hook request did not reach the window thread");
                    input->message_hook=SetWindowsHookExW(WH_GETMESSAGE,&QueuedMessages,nullptr,thread);
                    if(!input->message_hook)throw std::runtime_error("Native input message hook attach failed: "+std::to_string(GetLastError()));
                    *input->log << "native_game_queue_hook_installed hwnd=" << reinterpret_cast<UINT64>(hwnd) << " installer_thread=" << thread << " target_thread=" << thread << std::endl;
                    twinmeleon::logging::Checkpoint(twinmeleon::logging::Level::info,
                        "{\"event\":\"native_input_queue_hook_installed\",\"window\":"+std::to_string(reinterpret_cast<uintptr_t>(hwnd))+
                        ",\"installer_thread\":"+std::to_string(thread)+"}");
                }
                return 0;
            }
            // Destruction is real lifecycle traffic, including during a software input fixture.
            if (message == WM_CLOSE || message == WM_NCDESTROY) {
                // Retire our hook before the game's close procedure can remove
                // thread hooks. NCDESTROY remains the abrupt-destruction path.
                if(message==WM_CLOSE && input->closing)input->closing();
                input->Detach(message==WM_NCDESTROY);
                return CallWindowProcW(previous, hwnd, message, wparam, lparam);
            }
            return input->Handle(hwnd, message, wparam, lparam);
        }
        catch (const std::runtime_error& error) { input->failure(error.what()); return CallWindowProcW(previous, hwnd, message, wparam, lparam); }
    }
};
inline NativeGameInput* NativeGameInput::instance = nullptr;
}
