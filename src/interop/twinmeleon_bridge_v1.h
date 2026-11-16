#pragma once

// SPDX-License-Identifier: MIT
//
// This header is the neutral, versioned boundary between a capture-point provider and
// Twinmeleon. It intentionally contains no provider types or implementation details.

#include <stdint.h>

#define TWINMELEON_BRIDGE_ABI_V1 1U

#if defined(_WIN32)
#define TWINMELEON_BRIDGE_CALL __cdecl
#else
#define TWINMELEON_BRIDGE_CALL
#endif

enum twinmeleon_bridge_result_v1
{
    TWINMELEON_BRIDGE_OK_V1 = 0,
    TWINMELEON_BRIDGE_UNAVAILABLE_V1 = 1,
    TWINMELEON_BRIDGE_INVALID_ARGUMENT_V1 = 2,
    TWINMELEON_BRIDGE_INCOMPATIBLE_V1 = 3,
    TWINMELEON_BRIDGE_GPU_FAILURE_V1 = 4,
    TWINMELEON_BRIDGE_FRAME_MISMATCH_V1 = 5,
};

struct twinmeleon_capture_before_v1
{
    uint32_t struct_size;
    uint32_t abi_version;
    uint64_t frame_id;
    void *d3d11_device;
    void *d3d11_context;
    void *d3d12_device;
    void *d3d12_command_list;
    void *a_source_d3d12;
    uint32_t width;
    uint32_t height;
    uint32_t format;
    uint32_t source_state;
};

struct twinmeleon_publish_after_v1
{
    uint32_t struct_size;
    uint32_t abi_version;
    uint64_t frame_id;
    void *d3d11_device;
    void *d3d11_context;
    void *b_source_d3d11;
    void *game_output_d3d11;
    uint32_t width;
    uint32_t height;
    uint32_t format;
    uint32_t effect_enabled;
    uint32_t effect_running;
};

struct twinmeleon_bridge_api_v1
{
    uint32_t struct_size;
    uint32_t abi_version;
    enum twinmeleon_bridge_result_v1(TWINMELEON_BRIDGE_CALL *capture_before)(
        const struct twinmeleon_capture_before_v1 *args);
    enum twinmeleon_bridge_result_v1(TWINMELEON_BRIDGE_CALL *publish_after)(
        const struct twinmeleon_publish_after_v1 *args);
    void(TWINMELEON_BRIDGE_CALL *reset)();
};

typedef const struct twinmeleon_bridge_api_v1 *(TWINMELEON_BRIDGE_CALL *twinmeleon_get_bridge_v1_fn)();
