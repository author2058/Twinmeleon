#include "../src/backends/reshade/present_interval_backend.hpp"
#include "../src/compositor/d3d12_boundary_compositor.hpp"

#include <cstdlib>
#include <iostream>

namespace
{
void require(bool condition, const char *message)
{
    if (!condition)
    {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}
} // namespace

void run_present_interval_backend_tests()
{
    // Keep saved UI values and boundary GPU constants as separate contracts.
    static_assert(static_cast<std::uint32_t>(twinmeleon::display_mode::full_b) == 0);
    static_assert(static_cast<std::uint32_t>(twinmeleon::display_mode::full_a) == 1);
    static_assert(static_cast<std::uint32_t>(twinmeleon::display_mode::legacy_split_50_50) == 2);
    static_assert(static_cast<std::uint32_t>(twinmeleon::display_mode::wipe) == 3);
    static_assert(twinmeleon::d3d12_boundary_shader_mode(twinmeleon::display_mode::full_b) == 0);
    static_assert(twinmeleon::d3d12_boundary_shader_mode(twinmeleon::display_mode::full_a) == 1);
    static_assert(twinmeleon::d3d12_boundary_shader_mode(twinmeleon::display_mode::wipe) == 2);
    static_assert(twinmeleon::d3d12_boundary_shader_mode(
        twinmeleon::display_mode::legacy_split_50_50) == 2);

    // The consumer contract itself needs no graphics API header or raw handle.
    const twinmeleon::composition_pair<std::uint64_t> pair = {
        11, 12, 17, twinmeleon::display_mode::wipe, 0.25F,
    };
    require(pair.a == 11 && pair.b == 12 && pair.serial == 17 &&
        pair.mode == twinmeleon::display_mode::wipe && pair.wipe_position == 0.25F,
        "The common composition view lost its captured presentation metadata.");

    twinmeleon::present_interval_backend backend;

    backend.refresh(false);
    require(backend.configuration_valid(), "The ReShade overlay interval was rejected without techniques.");
    require(backend.capture_a_at_execute(), "The overlay interval did not request the pre-Present A capture.");
    require(backend.capture_b_at_overlay(), "The overlay interval did not request B at the pre-overlay boundary.");
    require(backend.b_label() == "Pre-overlay backbuffer", "The overlay interval reported the wrong B label.");

    backend.refresh(true);
    require(backend.configuration_valid(), "The ReShade overlay interval was rejected with techniques.");
    require(backend.capture_b_at_overlay(), "Techniques changed the semantic B boundary.");
    require(backend.b_label() == "Pre-overlay backbuffer", "Techniques changed the semantic B label.");
}
