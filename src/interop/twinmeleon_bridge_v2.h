#pragma once

// SPDX-License-Identifier: MIT
//
// ABI v2 extends the effect-boundary contract with a final D3D11 presentation
// callback on both sides of a provider-owned management overlay.

#include "twinmeleon_bridge_v1.h"

#define TWINMELEON_BRIDGE_ABI_V2 2U

enum twinmeleon_present_stage_v2
{
    TWINMELEON_PRESENT_BEFORE_TOOL_UI_V2 = 0,
    TWINMELEON_PRESENT_AFTER_TOOL_UI_V2 = 1,
};

struct twinmeleon_publish_present_v2
{
    uint32_t struct_size;
    uint32_t abi_version;
    uint64_t frame_id;
    void *d3d11_device;
    void *d3d11_context;
    void *back_buffer_d3d11;
    void *window_handle;
    uint32_t width;
    uint32_t height;
    uint32_t format;
    uint32_t stage;
    // OptiInput snapshot written by the provider before calling Twinmeleon.
    uint32_t input_focused;
    int32_t input_mouse_x;
    int32_t input_mouse_y;
    uint32_t input_mouse_buttons_down;
    float input_mouse_wheel;
    uint32_t input_keys_down[8];
    uint32_t input_last_pressed_key;
    uint32_t input_text_count;
    uint16_t input_text[32];
    // Written by Twinmeleon before returning. Cursor ownership and game-input
    // suppression are intentionally independent for staged verification.
    uint32_t input_capture_requested;
    uint32_t block_game_input_requested;
};

struct twinmeleon_bridge_api_v2
{
    uint32_t struct_size;
    uint32_t abi_version;
    enum twinmeleon_bridge_result_v1(TWINMELEON_BRIDGE_CALL *capture_before)(
        const struct twinmeleon_capture_before_v1 *args);
    enum twinmeleon_bridge_result_v1(TWINMELEON_BRIDGE_CALL *publish_after)(
        const struct twinmeleon_publish_after_v1 *args);
    enum twinmeleon_bridge_result_v1(TWINMELEON_BRIDGE_CALL *publish_present)(
        struct twinmeleon_publish_present_v2 *args);
    void(TWINMELEON_BRIDGE_CALL *reset)();
};

typedef const struct twinmeleon_bridge_api_v2 *(TWINMELEON_BRIDGE_CALL *twinmeleon_get_bridge_v2_fn)();
