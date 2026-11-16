#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

namespace twinmeleon
{
// API-independent addresses. These identify a binding and an offset, never a
// resource pointer, a Sample oracle, a game name or a guessed image shift.
enum class jitter_encoding : std::uint32_t { input_pixel, input_uv, input_ndc };
struct jitter_constant_binding
{
    std::uint32_t stage = 0, slot = 0, first_byte = 0, bytes = 0, packed_byte = 0;
    std::uint64_t shader_identity = 0;
    bool operator==(const jitter_constant_binding &) const = default;
};
struct jitter_constant_candidate
{
    jitter_constant_binding binding;
    std::uint32_t byte_offset = 0;
    jitter_encoding encoding = jitter_encoding::input_pixel;
    float scale_x = 1, scale_y = 1;
};
struct jitter_constant_rule
{
    jitter_constant_candidate candidate;
    bool flip_x = false, flip_y = false;
    float improvement = 0;
};
inline bool same_jitter_binding_layout(std::span<const jitter_constant_binding> a,
    std::span<const jitter_constant_binding> b) noexcept
{
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (a[i].stage != b[i].stage || a[i].slot != b[i].slot ||
            a[i].bytes != b[i].bytes || a[i].packed_byte != b[i].packed_byte ||
            a[i].shader_identity != b[i].shader_identity) return false;
    // first_byte is an upload-ring slice, not the shader variable's location.
    // Each A snapshot resolves the current slice and copies the same relative offset.
    return true;
}
inline std::array<float, 2> jitter_decode_scale(jitter_encoding encoding,
    std::uint32_t width, std::uint32_t height) noexcept
{
    const float factor = encoding == jitter_encoding::input_ndc ? 0.5F : 1.0F;
    return encoding == jitter_encoding::input_pixel ? std::array{1.0F, 1.0F}
        : std::array{width * factor, height * factor};
}
inline std::array<float, 2> jitter_read_pair(std::span<const std::byte> data,
    std::uint32_t offset) noexcept
{
    std::array<float, 2> value = {};
    if (offset <= data.size() && sizeof(value) <= data.size() - offset)
        std::memcpy(value.data(), data.data() + offset, sizeof(value));
    return value;
}
// Three actual constant snapshots prune invariant/invalid float2 locations.
// Values are hypotheses: only the GPU temporal experiment validates them.
inline std::vector<jitter_constant_candidate> discover_jitter_constants(
    std::span<const jitter_constant_binding> bindings,
    const std::array<std::vector<std::byte>, 3> &snapshots,
    std::uint32_t width, std::uint32_t height)
{
    std::vector<jitter_constant_candidate> result;
    std::vector<std::array<float, 6>> histories;
    for (const auto &binding : bindings)
        for (std::uint32_t offset = 0; offset + 8 <= binding.bytes; offset += 4)
            for (const auto encoding : {jitter_encoding::input_pixel,
                    jitter_encoding::input_uv, jitter_encoding::input_ndc})
            {
                const auto scale = jitter_decode_scale(encoding, width, height);
                std::array<float, 6> history = {};
                bool valid = true;
                for (std::size_t frame = 0; frame < 3; ++frame)
                {
                    const auto &snapshot = snapshots[frame];
                    if (binding.packed_byte + offset > snapshot.size() ||
                        snapshot.size() - binding.packed_byte - offset < 8) { valid = false; break; }
                    const auto pair = jitter_read_pair(snapshot, binding.packed_byte + offset);
                    for (std::size_t axis = 0; axis < 2; ++axis)
                    {
                        const float value = pair[axis] * scale[axis];
                        // First implementation tests subpixel jitter, with an
                        // explicitly provisional 0.75 input-pixel search range.
                        if (!std::isfinite(value) || std::abs(value) > 0.75F) valid = false;
                        history[frame * 2 + axis] = value;
                    }
                }
                if (!valid || (history[0] == history[2] && history[0] == history[4] &&
                    history[1] == history[3] && history[1] == history[5])) continue;
                // Aliased constants in several stages would otherwise pretend
                // to be different competing variables. Keep one read location.
                if (std::find(histories.begin(), histories.end(), history) != histories.end()) continue;
                histories.push_back(history);
                result.push_back({binding, offset, encoding, scale[0], scale[1]});
            }
    return result;
}
struct jitter_temporal_score { float error = 0, frames = 0, reserved1 = 0, reserved2 = 0; };
inline std::uint32_t best_jitter_variant(std::span<const jitter_temporal_score> scores,
    float &improvement) noexcept
{
    improvement = 0;
    if (scores.empty() || !std::isfinite(scores[0].error) ||
        !std::isfinite(scores[0].frames) || scores[0].frames <= 0 || scores[0].error <= 0) return 0;
    std::uint32_t best = 0;
    for (std::uint32_t i = 1; i < scores.size(); ++i)
        if (scores[i].frames == scores[0].frames && std::isfinite(scores[i].error) &&
            scores[i].error >= 0 && scores[i].error < scores[best].error) best = i;
    improvement = (scores[0].error - scores[best].error) / scores[0].error;
    return best;
}
} // namespace twinmeleon
