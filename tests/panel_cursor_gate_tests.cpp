#include "../src/input/panel_cursor_gate.hpp"
#include <cstdlib>
#include <iostream>

namespace
{
void require(bool condition, const char *message)
{
    if (!condition) { std::cerr << message << '\n'; std::exit(EXIT_FAILURE); }
}
}

void run_panel_cursor_gate_tests()
{
    twinmeleon::panel_cursor_gate gate;
    int owner_a = 0, owner_b = 0;
    const HWND game = reinterpret_cast<HWND>(1);
    const HWND child = reinterpret_cast<HWND>(2);
    const HWND other = reinterpret_cast<HWND>(3);
    const auto is_child = [=](HWND parent, HWND candidate) { return parent == game && candidate == child; };
    unsigned forwarded = 0;
    const auto forward = [&] { ++forwarded; return FALSE; };

    require(!gate.relocate(game, is_child, forward) && forwarded == 1,
        "Closed panel swallowed the real SetCursorPos result.");
    gate.publish(&owner_a, game);
    require(gate.relocate(game, is_child, forward) && forwarded == 1,
        "A visible foreground panel let the game warp its free cursor.");

    // No overlay frame or owner publication occurs across this focus cycle.
    // The first refocus call must already be suppressed, even when the pointer
    // has left the panel, no control is active and no mouse button is held.
    require(!gate.relocate(other, is_child, forward) && forwarded == 2,
        "An unfocused panel retained the foreground application's cursor.");
    require(gate.relocate(game, is_child, forward) && forwarded == 2,
        "Refocusing required an overlay frame before cursor ownership returned.");
    require(gate.relocate(child, is_child, forward) && forwarded == 2,
        "A child game window bypassed panel cursor ownership.");
    require(!gate.relocate(nullptr, is_child, forward) && forwarded == 3,
        "An inactive desktop was treated as an owned game window.");

    gate.publish(&owner_b, game);
    gate.publish(&owner_a, nullptr);
    require(gate.relocate(game, is_child, forward) && forwarded == 3,
        "Retiring one runtime removed another runtime's visible panel.");
    gate.publish(&owner_b, nullptr);
    require(!gate.relocate(game, is_child, forward) && forwarded == 4,
        "Closing the last panel did not restore ordinary game cursor control.");
    require(gate.suppressed() == 4, "Suppressed cursor requests were not counted exactly.");
    const auto arrow=reinterpret_cast<HCURSOR>(1),hand=reinterpret_cast<HCURSOR>(2);
    gate.publish(&owner_a,game);gate.publish_image(&owner_a,hand);
    require(gate.has_image_request(),"A link shape publication was not visible at the API boundary.");
    for(unsigned i=0;i<20;++i)require(gate.image(game,arrow,is_child)==hand,"A competing game cursor request broke a retained link shape.");
    require(gate.image(child,arrow,is_child)==hand,"A child game window bypassed the link shape.");
    require(gate.image(other,arrow,is_child)==arrow && gate.image(nullptr,arrow,is_child)==arrow,"A link shape affected another foreground window.");
    require(gate.image(game,nullptr,is_child)==nullptr,"A link shape forced a hidden system cursor visible.");
    gate.publish(&owner_b,game);gate.publish_image(&owner_b,hand);gate.publish(&owner_a,nullptr);
    require(gate.image(game,arrow,is_child)==hand,"Retiring one runtime removed another runtime's link shape.");
    gate.publish_image(&owner_b,nullptr);
    require(!gate.has_image_request() && gate.image(game,arrow,is_child)==arrow,"Leaving the last link did not release cursor shape control.");
    gate.publish(&owner_b,nullptr);
    std::cout << "Panel cursor focus, retirement and passthrough gate tests passed.\n";
}
