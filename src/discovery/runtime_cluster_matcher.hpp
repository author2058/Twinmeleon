#pragma once

#include "runtime_match_score.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>

namespace twinmeleon
{
enum class runtime_cluster_state : std::uint8_t
{
    seeking_candidate,
    matching_cluster,
    seeking_next_cluster,
};

enum class runtime_token_acceptance : std::uint8_t
{
    accepted,
    bind_failed,
    capture_failed,
};

enum class runtime_cluster_outcome : std::uint8_t
{
    seeking_miss,
    candidate_started,
    candidate_start_failed,
    token_advanced,
    cluster_completed,
    cluster_search_miss,
    cluster_attempt_rejected,
    cluster_attempt_restarted,
    candidate_completed,
    candidate_rejected,
    candidate_restarted,
    candidate_restart_failed,
    bind_failed,
    capture_failed,
    invalid_configuration,
};

struct runtime_cluster_result
{
    static constexpr std::size_t no_token = std::numeric_limits<std::size_t>::max();

    runtime_cluster_outcome outcome = runtime_cluster_outcome::seeking_miss;
    runtime_token_acceptance acceptance = runtime_token_acceptance::accepted;
    std::size_t matched_token = no_token;
    std::size_t rejected_token = no_token;
};

// Matches exact token sequences inside independently declared work clusters.
// Actions observed while seeking the next cluster do not become a wildcard,
// countable interval or matching condition; they are outside every cluster.
class runtime_cluster_matcher
{
    struct unscored
    {
        runtime_candidate_score operator()() const noexcept { return {}; }
    };
    struct committed_binding
    {
        bool operator()(std::size_t) const noexcept { return false; }
    };

public:
    void reset() noexcept
    {
        state_ = runtime_cluster_state::seeking_candidate;
        next_token_ = 0;
        current_cluster_start_ = 0;
        cluster_anchor_score_ = {};
    }

    void reset_statistics() noexcept
    {
        candidate_starts_ = 0;
        candidate_rejections_ = 0;
        cluster_attempt_rejections_ = 0;
        completed_candidates_ = 0;
        last_rejected_token_ = 0;
        binding_replacements_ = 0;
    }

    runtime_cluster_state state() const noexcept { return state_; }
    std::size_t next_token() const noexcept { return next_token_; }
    std::uint64_t candidate_starts() const noexcept { return candidate_starts_; }
    std::uint64_t candidate_rejections() const noexcept { return candidate_rejections_; }
    std::uint64_t cluster_attempt_rejections() const noexcept
    {
        return cluster_attempt_rejections_;
    }
    std::uint64_t completed_candidates() const noexcept { return completed_candidates_; }
    std::size_t last_rejected_token() const noexcept { return last_rejected_token_; }
    std::uint64_t binding_replacements() const noexcept { return binding_replacements_; }

    template <typename IsClusterStart, typename Matches, typename BeginCandidate,
        typename BeginClusterAttempt, typename AcceptToken, typename RejectClusterAttempt,
        typename RejectCandidate, typename MatchScore = unscored,
        typename CanReplaceBinding = committed_binding>
    runtime_cluster_result observe(
        std::size_t token_count,
        IsClusterStart &&is_cluster_start,
        Matches &&matches,
        BeginCandidate &&begin_candidate,
        BeginClusterAttempt &&begin_cluster_attempt,
        AcceptToken &&accept_token,
        RejectClusterAttempt &&reject_cluster_attempt,
        RejectCandidate &&reject_candidate,
        MatchScore match_score = {},
        CanReplaceBinding can_replace_binding = {}) noexcept
    {
        if (token_count == 0 || !is_cluster_start(0))
        {
            reset();
            return { runtime_cluster_outcome::invalid_configuration };
        }

        if (state_ == runtime_cluster_state::seeking_candidate)
        {
            return try_start(
                token_count,
                false,
                is_cluster_start,
                matches,
                begin_candidate,
                accept_token,
                reject_candidate,
                match_score);
        }

        if (next_token_ >= token_count)
        {
            const std::size_t rejected = next_token_;
            reject(rejected, reject_candidate);
            runtime_cluster_result result { runtime_cluster_outcome::invalid_configuration };
            result.rejected_token = rejected;
            return result;
        }

        if (state_ == runtime_cluster_state::seeking_next_cluster)
        {
            if (!is_cluster_start(next_token_))
            {
                const std::size_t rejected = next_token_;
                reject(rejected, reject_candidate);
                runtime_cluster_result result { runtime_cluster_outcome::invalid_configuration };
                result.rejected_token = rejected;
                return result;
            }
            // A valid consumer takes precedence over reconsidering its producer.
            if (matches(next_token_))
            {
                begin_cluster_attempt(next_token_);
                current_cluster_start_ = next_token_;
                return accept_matched(token_count, is_cluster_start, accept_token,
                    reject_candidate, match_score);
            }
            // Challenge only the most recent completed singleton, before its
            // consumer cluster starts. Multi-token clusters remain contiguous;
            // no command history or GPU images are buffered here. The adapter
            // must explicitly certify that the binding/copy is still private.
            if (current_cluster_start_ != 0 &&
                current_cluster_start_ + 1 == next_token_ &&
                can_replace_binding(current_cluster_start_) &&
                matches(current_cluster_start_) &&
                runtime_score_strictly_better(match_score(), cluster_anchor_score_))
            {
                const std::size_t replacement = current_cluster_start_;
                reject_cluster_attempt(replacement);
                next_token_ = replacement;
                begin_cluster_attempt(replacement);
                ++binding_replacements_;
                return accept_matched(token_count, is_cluster_start, accept_token,
                    reject_candidate, match_score);
            }
            return { runtime_cluster_outcome::cluster_search_miss };
        }

        if (matches(next_token_))
        {
            return accept_matched(
                token_count, is_cluster_start, accept_token, reject_candidate, match_score);
        }

        const std::size_t rejected = next_token_;
        if (current_cluster_start_ != 0)
        {
            const std::size_t cluster_start = current_cluster_start_;
            ++cluster_attempt_rejections_;
            last_rejected_token_ = rejected;
            reject_cluster_attempt(cluster_start);
            next_token_ = cluster_start;
            state_ = runtime_cluster_state::seeking_next_cluster;

            runtime_cluster_result result;
            result.rejected_token = rejected;
            if (!matches(cluster_start))
            {
                result.outcome = runtime_cluster_outcome::cluster_attempt_rejected;
                return result;
            }

            begin_cluster_attempt(cluster_start);
            current_cluster_start_ = cluster_start;
            result = accept_matched(
                token_count, is_cluster_start, accept_token, reject_candidate, match_score);
            result.rejected_token = rejected;
            if (result.acceptance == runtime_token_acceptance::accepted &&
                result.outcome != runtime_cluster_outcome::candidate_completed)
            {
                result.outcome = runtime_cluster_outcome::cluster_attempt_restarted;
            }
            return result;
        }
        reject(rejected, reject_candidate);
        runtime_cluster_result result = try_start(
            token_count,
            true,
            is_cluster_start,
            matches,
            begin_candidate,
            accept_token,
            reject_candidate,
            match_score);
        result.rejected_token = rejected;
        return result;
    }

private:
    template <typename IsClusterStart, typename AcceptToken, typename RejectCandidate,
        typename MatchScore>
    runtime_cluster_result accept_matched(
        std::size_t token_count,
        IsClusterStart &is_cluster_start,
        AcceptToken &accept_token,
        RejectCandidate &reject_candidate,
        MatchScore &match_score) noexcept
    {
        const std::size_t matched = next_token_;
        const runtime_candidate_score evidence = match_score();
        const runtime_token_acceptance acceptance = accept_token(matched);
        if (acceptance != runtime_token_acceptance::accepted)
        {
            reject(matched, reject_candidate);
            runtime_cluster_result result;
            result.outcome = acceptance == runtime_token_acceptance::bind_failed
                ? runtime_cluster_outcome::bind_failed
                : runtime_cluster_outcome::capture_failed;
            result.acceptance = acceptance;
            result.matched_token = matched;
            result.rejected_token = matched;
            return result;
        }

        if (is_cluster_start(matched))
            cluster_anchor_score_ = evidence;
        ++next_token_;
        runtime_cluster_result result;
        result.matched_token = matched;
        if (next_token_ == token_count)
        {
            ++completed_candidates_;
            reset();
            result.outcome = runtime_cluster_outcome::candidate_completed;
        }
        else if (is_cluster_start(next_token_))
        {
            state_ = runtime_cluster_state::seeking_next_cluster;
            result.outcome = runtime_cluster_outcome::cluster_completed;
        }
        else
        {
            state_ = runtime_cluster_state::matching_cluster;
            result.outcome = runtime_cluster_outcome::token_advanced;
        }
        return result;
    }

    template <typename IsClusterStart, typename Matches, typename BeginCandidate,
        typename AcceptToken, typename RejectCandidate, typename MatchScore>
    runtime_cluster_result try_start(
        std::size_t token_count,
        bool restarting,
        IsClusterStart &is_cluster_start,
        Matches &matches,
        BeginCandidate &begin_candidate,
        AcceptToken &accept_token,
        RejectCandidate &reject_candidate,
        MatchScore &match_score) noexcept
    {
        if (!matches(0))
        {
            return { restarting ? runtime_cluster_outcome::candidate_rejected
                                : runtime_cluster_outcome::seeking_miss };
        }

        ++candidate_starts_;
        if (!begin_candidate())
        {
            reject(0, reject_candidate);
            runtime_cluster_result result {
                restarting ? runtime_cluster_outcome::candidate_restart_failed
                           : runtime_cluster_outcome::candidate_start_failed };
            result.rejected_token = 0;
            return result;
        }

        next_token_ = 0;
        current_cluster_start_ = 0;
        runtime_cluster_result result = accept_matched(
            token_count, is_cluster_start, accept_token, reject_candidate, match_score);
        if (result.acceptance != runtime_token_acceptance::accepted)
        {
            result.outcome = restarting ? runtime_cluster_outcome::candidate_restart_failed
                                        : runtime_cluster_outcome::candidate_start_failed;
            return result;
        }
        if (result.outcome != runtime_cluster_outcome::candidate_completed)
        {
            result.outcome = restarting ? runtime_cluster_outcome::candidate_restarted
                                        : runtime_cluster_outcome::candidate_started;
        }
        return result;
    }

    template <typename RejectCandidate>
    void reject(std::size_t token, RejectCandidate &reject_candidate) noexcept
    {
        ++candidate_rejections_;
        last_rejected_token_ = token;
        reject_candidate();
        reset();
    }

    runtime_cluster_state state_ = runtime_cluster_state::seeking_candidate;
    std::size_t next_token_ = 0;
    std::size_t current_cluster_start_ = 0;
    runtime_candidate_score cluster_anchor_score_;
    std::uint64_t binding_replacements_ = 0;
    std::uint64_t candidate_starts_ = 0;
    std::uint64_t candidate_rejections_ = 0;
    std::uint64_t cluster_attempt_rejections_ = 0;
    std::uint64_t completed_candidates_ = 0;
    std::size_t last_rejected_token_ = 0;
};
} // namespace twinmeleon
