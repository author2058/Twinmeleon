#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <vector>

namespace twinmeleon
{
// API-neutral facts supplied by an observer. A binding is evidence of a
// possible access, not proof that a shader actually used the resource.
struct resource_chain_pass
{
    std::size_t action = 0;
    std::set<std::uint64_t> reads;
    std::set<std::uint64_t> writes;
    bool bindings_complete = false;
    std::uint64_t shader_hash = 0;
    // A clear is a real write, but cannot establish the source of later scene
    // content. Keep it in version/ancestry analysis without mistaking it for
    // a visible producer when discovering opaque-work exits.
    bool constant_write = false;
};

enum class resource_chain_kind : std::uint8_t
{
    same_resource,
    handoff,
};

struct resource_chain_candidate
{
    resource_chain_kind kind = resource_chain_kind::same_resource;
    std::size_t first = 0;
    std::size_t last = 0;
    std::uint64_t input = 0;
    std::uint64_t output = 0;
    bool bindings_complete = false;
};

// A bounded, version-aware edge from a selected effect pass. A bound SRV is
// only evidence of a possible read, so callers must still rank and preview
// these edges instead of treating them as proven data flow. `consumer ==
// passes.size()` means this output version had no observed reader; the
// overwrite flag distinguishes a replaced version from a terminal one.
struct resource_chain_effect_edge
{
    std::size_t producer = 0;
    std::size_t consumer = 0;
    std::uint64_t resource = 0;
    bool bindings_complete = false;
    bool overwritten_before_read = false;
    // First possible consumer whose shader also occurs in OFF. An effect may
    // read its own intermediate output before this exit. Like `consumer`, the
    // sentinel is passes.size(); this is not a proven shader access or copy point.
    std::size_t shared_consumer = 0;
    bool shared_consumer_version_uncertain = false;
    bool selected_shared_exit = false;
};

struct resource_chain_ancestry
{
    std::set<std::size_t> passes;
    std::set<std::uint64_t> possible_resources;
};

struct resource_chain_unwritten_read
{
    std::size_t consumer = 0;
    std::uint64_t resource = 0;
};

// A first read without a preceding public content producer is a possible opaque-work
// exit, not proof of a producer: immutable textures and history also qualify.
// API adapters must offer encodable boundaries, then use OFF exclusion,
// recurrence and the common surface/site score rather than inventing a shader.
inline std::vector<resource_chain_unwritten_read> discover_unwritten_reads(
    const std::vector<resource_chain_pass> &passes)
{
    std::set<std::uint64_t> written, read;
    std::vector<resource_chain_unwritten_read> result;
    for (std::size_t index = 0; index < passes.size(); ++index)
    {
        for (const auto resource : passes[index].reads)
            if (resource != 0 && read.insert(resource).second && !written.contains(resource))
                result.push_back({index, resource});
        if (!passes[index].constant_write)
            written.insert(passes[index].writes.begin(), passes[index].writes.end());
    }
    return result;
}

// Follow the latest observed writer of each possibly-read resource backwards
// from a known display target. This is an evidence-weighting upper bound:
// bound SRVs do not prove the shader actually sampled them.
inline resource_chain_ancestry discover_resource_chain_ancestry(
    const std::vector<resource_chain_pass> &passes, std::uint64_t target)
{
    resource_chain_ancestry result;
    if (target == 0)
        return result;
    std::set<std::uint64_t> needed = {target};
    result.possible_resources.insert(target);
    for (std::size_t index = passes.size(); index-- > 0;)
    {
        const auto &pass = passes[index];
        bool contributes = false;
        for (const auto resource : pass.writes)
            contributes |= needed.erase(resource) != 0;
        if (!contributes)
            continue;
        result.passes.insert(index);
        needed.insert(pass.reads.begin(), pass.reads.end());
        result.possible_resources.insert(pass.reads.begin(), pass.reads.end());
    }
    return result;
}

inline std::vector<resource_chain_effect_edge> discover_effect_output_edges(
    const std::vector<resource_chain_pass> &passes,
    const std::set<std::uint64_t> &selected_shader_hashes,
    const std::set<std::uint64_t> &shared_shader_hashes = {})
{
    std::vector<resource_chain_effect_edge> result;
    for (std::size_t producer = 0; producer < passes.size(); ++producer)
    {
        const auto &effect = passes[producer];
        if (effect.shader_hash == 0 ||
            !selected_shader_hashes.contains(effect.shader_hash))
            continue;
        const auto first_edge = result.size();
        std::size_t first_shared_consumer = passes.size();
        for (const auto resource : effect.writes)
        {
            std::size_t consumer = passes.size();
            bool complete = effect.bindings_complete;
            bool overwritten = false;
            for (std::size_t next = producer + 1; next < passes.size(); ++next)
            {
                const auto &pass = passes[next];
                complete &= pass.bindings_complete;
                if (pass.reads.contains(resource))
                {
                    consumer = next;
                    break;
                }
                if (pass.writes.contains(resource))
                {
                    overwritten = true;
                    break; // The observed version was replaced before a read.
                }
            }
            resource_chain_effect_edge edge = {producer, consumer, resource,
                complete, overwritten, passes.size(), false};
            // Shared shader identity and possible resource access are common
            // facts, not API-specific exit choreography. Keep a possible exit
            // after intervening writes, but preserve the version uncertainty.
            // API compilers still have to establish their own safe anchors.
            if (!effect.reads.empty() && !shared_shader_hashes.empty())
            {
                bool uncertain = !effect.bindings_complete;
                for (std::size_t next = producer + 1; next < passes.size(); ++next)
                {
                    const auto &pass = passes[next];
                    uncertain |= !pass.bindings_complete;
                    if (!pass.writes.empty() && pass.reads.contains(resource) &&
                        pass.shader_hash != 0 && shared_shader_hashes.contains(pass.shader_hash))
                    {
                        edge.shared_consumer = next;
                        edge.shared_consumer_version_uncertain = uncertain;
                        if (next < first_shared_consumer)
                            first_shared_consumer = next;
                        break;
                    }
                    uncertain |= pass.writes.contains(resource);
                }
            }
            result.push_back(edge);
        }
        // One producer may write multiple resources. Select every output
        // participating in its earliest shared consumer, with deterministic
        // resource order; later alternatives remain in the result for preview.
        for (std::size_t index = first_edge; index < result.size(); ++index)
            result[index].selected_shared_exit = first_shared_consumer < passes.size() &&
                result[index].shared_consumer == first_shared_consumer;
    }
    return result;
}

// A direct effect output or the next observed consumer's output is possible
// B evidence. This is a soft association, not proof of which pixel was written.
// Prefer the shared/OFF exit over an effect's own intermediate consumer. Do
// not award that association when its observed output version was replaced or
// the intervening access evidence is incomplete; keep the candidate itself.
inline bool effect_output_resource_linked(const std::vector<resource_chain_pass> &passes,
    const resource_chain_effect_edge &edge, std::uint64_t resource)
{
    if (resource == edge.resource)
        return true;
    if (edge.selected_shared_exit && edge.shared_consumer < passes.size())
        return !edge.shared_consumer_version_uncertain &&
            passes[edge.shared_consumer].writes.contains(resource);
    return edge.consumer < passes.size() && edge.bindings_complete &&
        !edge.overwritten_before_read && passes[edge.consumer].writes.contains(resource);
}

inline bool resource_sets_intersect(const std::set<std::uint64_t> &left,
    const std::set<std::uint64_t> &right)
{
    for (const auto resource : left)
        if (right.contains(resource))
            return true;
    return false;
}

// Latest observed effect writer feeding this pass before a compiler-supplied
// anchor. The action boundary belongs to the API compiler, but shader
// difference and resource linkage do not. This selects fingerprint context,
// not proven ownership of the current pixel version or a safe copy command.
inline std::optional<std::size_t> latest_effect_input_writer(
    const std::vector<resource_chain_pass> &passes, std::size_t producer,
    std::size_t before_action, const std::set<std::uint64_t> &shared_shader_hashes)
{
    if (producer >= passes.size())
        return std::nullopt;
    for (std::size_t index = producer; index-- > 0;)
    {
        const auto &candidate = passes[index];
        if (candidate.action < before_action && !candidate.reads.empty() &&
            !candidate.writes.empty() && candidate.shader_hash != 0 &&
            !shared_shader_hashes.contains(candidate.shader_hash) &&
            resource_sets_intersect(candidate.writes, passes[producer].reads))
            return index;
    }
    return std::nullopt;
}

inline bool resource_chain_reaches(const std::vector<resource_chain_pass> &passes,
    std::size_t first, std::size_t last)
{
    if (first >= last || last >= passes.size())
        return false;
    std::set<std::uint64_t> reachable = passes[first].writes;
    for (std::size_t index = first + 1; index < last; ++index)
    {
        const auto &pass = passes[index];
        if (!pass.reads.empty() && !pass.writes.empty() &&
            resource_sets_intersect(reachable, pass.reads))
            reachable.insert(pass.writes.begin(), pass.writes.end());
    }
    return resource_sets_intersect(reachable, passes[last].reads);
}

inline std::vector<resource_chain_candidate> discover_resource_chain_candidates(
    const std::vector<resource_chain_pass> &passes)
{
    std::vector<resource_chain_candidate> candidates;
    for (std::size_t first = 0; first < passes.size(); ++first)
    {
        const auto &producer = passes[first];
        if (producer.reads.empty() || producer.writes.empty())
            continue;
        for (std::size_t last = first + 1; last < passes.size(); ++last)
        {
            const auto &consumer = passes[last];
            if (consumer.reads.empty() && consumer.writes.empty())
                continue;
            const bool connected = resource_chain_reaches(passes, first, last);
            bool interval_complete = producer.bindings_complete && consumer.bindings_complete;
            for (std::size_t intermediate = first + 1; intermediate < last; ++intermediate)
                interval_complete &= passes[intermediate].bindings_complete;
            for (const auto input : producer.reads)
            {
                // This form also covers in-place effects. It does not require
                // the input and output to have the same extent or format.
                if (connected && consumer.writes.contains(input))
                    candidates.push_back({resource_chain_kind::same_resource,
                        first, last, input, input,
                        interval_complete});
                for (const auto output : producer.writes)
                {
                    if (output != input && consumer.reads.contains(output))
                        candidates.push_back({resource_chain_kind::handoff,
                            first, last, input, output,
                            producer.bindings_complete && consumer.bindings_complete});
                }
            }
        }
    }
    return candidates;
}
} // namespace twinmeleon
