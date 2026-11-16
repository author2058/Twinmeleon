#pragma once

#include "resource_chain_candidates.hpp"
#include "resource_chain_recurrence.hpp"
#include "runtime_resource_similarity.hpp"

#include <algorithm>
#include <string>
#include <utility>

namespace twinmeleon
{
struct resource_chain_surface
{
    std::uint64_t width = 0, height = 0, format = 0, capabilities = 0;
};

// An API compiler offers only anchors it can actually encode. `anchor` is its
// opaque local index, not a portable GPU command or a persisted resource ID.
struct resource_chain_capture_site
{
    std::size_t anchor = 0, action = 0;
    std::uint64_t resource = 0;
    resource_chain_surface surface;
};

struct resource_chain_site_scope
{
    std::size_t effect_begin = 0, output_begin = 0;
    std::uint64_t output_resource = 0;
    resource_chain_surface output, display;
    std::set<std::uint64_t> input_related, output_related;
    bool contributes_to_display = false;
};

inline resource_chain_site_scope effect_capture_site_scope(
    const std::vector<resource_chain_pass> &passes,
    const resource_chain_effect_edge &edge, std::size_t effect_begin,
    const std::set<std::uint64_t> &shared_hashes,
    const resource_chain_ancestry &ancestry)
{
    resource_chain_site_scope scope;
    scope.effect_begin = effect_begin;
    scope.output_begin = passes[edge.producer].action + 1;
    scope.output_resource = edge.resource;
    scope.input_related = ancestry.possible_resources;
    scope.input_related.insert(passes[edge.producer].reads.begin(),
        passes[edge.producer].reads.end());
    const auto upstream = latest_effect_input_writer(passes, edge.producer,
        effect_begin, shared_hashes);
    if (upstream && passes[*upstream].bindings_complete)
        scope.input_related.insert(passes[*upstream].writes.begin(),
            passes[*upstream].writes.end());
    scope.output_related = ancestry.possible_resources;
    scope.output_related.insert(edge.resource);
    const auto consumer = edge.selected_shared_exit ? edge.shared_consumer : edge.consumer;
    if (consumer < passes.size())
        for (const auto resource : passes[consumer].writes)
            if (effect_output_resource_linked(passes, edge, resource))
                scope.output_related.insert(resource);
    scope.contributes_to_display = ancestry.passes.contains(edge.producer);
    return scope;
}

inline bool similar_surface_aspect(const resource_chain_surface &a,
    const resource_chain_surface &b) noexcept
{
    const auto first = a.width * b.height, second = b.width * a.height;
    const auto larger = std::max(first, second), smaller = std::min(first, second);
    return larger != 0 && (larger - smaller) * 100 <= larger * 2;
}

inline int capture_site_score(const resource_chain_capture_site &site,
    const resource_chain_site_scope &scope, bool input) noexcept
{
    const auto &shape = site.surface;
    const bool aspect = similar_surface_aspect(shape, scope.output);
    if (input)
        return ((shape.capabilities & 5U) != 0 ? 20 : 0) +
            static_cast<int>(runtime_resource_similarity::frame_input_evidence(
                shape.format, shape.capabilities)) +
            (scope.input_related.contains(site.resource) ? 12 : 0) +
            (aspect ? 12 : 0) + (shape.width <= scope.output.width &&
                shape.height <= scope.output.height ? 5 : 0);
    return (scope.output_related.contains(site.resource) ? 30 : 0) +
        (site.resource == scope.output_resource ? 20 : 0) +
        (shape.width == scope.output.width && shape.height == scope.output.height ? 20 : 0) +
        (aspect ? 10 : 0);
}

struct resource_chain_site_pair
{
    resource_chain_capture_site a, b;
    int score = 0;
};

// All sites are ranked before the existing per-side budget. For each resource
// choose the last input / first output anchor in this scope; this deduplication
// does not prove that unobserved writes left its pixel version unchanged.
// Extent, format, relation and unknown evidence never become eligibility gates.
inline std::vector<resource_chain_capture_site> rank_capture_sites(
    std::vector<resource_chain_capture_site> sites,
    const resource_chain_site_scope &scope, bool input,
    std::size_t maximum, bool &limited)
{
    std::stable_sort(sites.begin(), sites.end(), [input](const auto &a, const auto &b) {
        return input ? a.action > b.action : a.action < b.action;
    });
    std::set<std::uint64_t> seen;
    std::erase_if(sites, [&](const auto &site) {
        return (input ? site.action >= scope.effect_begin : site.action < scope.output_begin) ||
            !seen.insert(site.resource).second;
    });
    std::stable_sort(sites.begin(), sites.end(), [&](const auto &a, const auto &b) {
        return capture_site_score(a, scope, input) > capture_site_score(b, scope, input);
    });
    limited |= sites.size() > maximum;
    sites.resize(std::min(maximum, sites.size()));
    return sites;
}

inline std::vector<resource_chain_site_pair> pair_capture_sites(
    std::vector<resource_chain_capture_site> inputs,
    std::vector<resource_chain_capture_site> outputs,
    const resource_chain_site_scope &scope, std::size_t maximum_per_side, bool &limited)
{
    const auto a_sites = rank_capture_sites(std::move(inputs), scope, true, maximum_per_side, limited);
    const auto b_sites = rank_capture_sites(std::move(outputs), scope, false, maximum_per_side, limited);
    const auto output_area = scope.output.width * scope.output.height;
    const auto display_area = scope.display.width * scope.display.height;
    const int area_score = output_area != 0 && display_area != 0
        ? static_cast<int>(100 * std::min(output_area, display_area) /
            std::max(output_area, display_area)) : 0;
    std::vector<resource_chain_site_pair> result;
    for (const auto &a : a_sites)
        for (const auto &b : b_sites)
            if (a.action < b.action)
                result.push_back({a, b, capture_site_score(a, scope, true) +
                    capture_site_score(b, scope, false) + area_score +
                    (scope.contributes_to_display ? 10 : 0)});
    return result;
}

struct resource_chain_anchor_evidence
{
    bool source_identity_known = true;
    bool output_version_known = true;
    bool accesses_complete = true;
    bool graphics_output = false;

    [[nodiscard]] int score() const noexcept
    {
        return (source_identity_known ? 40 : 0) + (output_version_known ? 40 : 0) +
            (accesses_complete ? 20 : 0) + (graphics_output ? 40 : 0);
    }
};

// Same best-effort policy for both compilers: retain the strongest encodable
// representative and site evidence; accumulate anchor uncertainty separately.
// A weaker same-signature instance must not erase a better preview choice.
// This runs during generation, never in the real-time matching path.
struct resource_chain_ranked_program
{
    resource_chain_recurrence recurrence;
    std::string program;
    resource_chain_anchor_evidence evidence;
    int score = -1, site_score = -1, representative_score = -1;
    std::uint64_t output_width = 0, output_height = 0;

    void observe(std::size_t frame, int site_score_value, resource_chain_anchor_evidence facts,
        std::string compiled, resource_chain_surface output)
    {
        recurrence.observe(frame);
        const int total = site_score_value + facts.score();
        site_score = std::max(site_score, site_score_value);
        evidence.source_identity_known &= facts.source_identity_known;
        evidence.output_version_known &= facts.output_version_known;
        evidence.accesses_complete &= facts.accesses_complete;
        evidence.graphics_output |= facts.graphics_output;
        score = site_score + evidence.score();
        if (total > representative_score)
        {
            representative_score = total;
            program = std::move(compiled);
            output_width = output.width;
            output_height = output.height;
        }
    }
};
} // namespace twinmeleon
