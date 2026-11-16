#include "../src/discovery/runtime_cluster_matcher.hpp"
#include "../src/discovery/runtime_relation_candidates.hpp"

#include <cstdlib>
#include <iostream>
#include <vector>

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

struct cluster_fixture
{
    twinmeleon::runtime_cluster_matcher matcher;
    std::vector<int> tokens;
    std::vector<bool> cluster_starts;
    int action = 0;
    std::size_t begin_count = 0;
    std::size_t begin_cluster_count = 0;
    std::size_t reject_count = 0;
    std::size_t reject_cluster_count = 0;
    std::size_t fail_bind_at = twinmeleon::runtime_cluster_result::no_token;
    std::size_t fail_capture_at = twinmeleon::runtime_cluster_result::no_token;
    bool allow_replacement = false;
    bool scored = false;
    std::uint32_t action_score = 100;
    twinmeleon::runtime_candidate_score matched_score, accumulated_score, snapshot_score;

    twinmeleon::runtime_cluster_result observe(int value, std::uint32_t score = 100)
    {
        action = value;
        action_score = score;
        return matcher.observe(
            tokens.size(),
            [&](std::size_t index) noexcept {
                return index < cluster_starts.size() && cluster_starts[index];
            },
            [&](std::size_t index) noexcept {
                matched_score = scored ? twinmeleon::runtime_candidate_score{action_score, 100} :
                    twinmeleon::runtime_candidate_score{};
                return index < tokens.size() && tokens[index] == action;
            },
            [&]() noexcept {
                ++begin_count;
                accumulated_score = {};
                return true;
            },
            [&](std::size_t) noexcept {
                ++begin_cluster_count;
                snapshot_score = accumulated_score;
            },
            [&](std::size_t index) noexcept {
                if (index == fail_bind_at)
                    return twinmeleon::runtime_token_acceptance::bind_failed;
                if (index == fail_capture_at)
                    return twinmeleon::runtime_token_acceptance::capture_failed;
                accumulated_score.score += matched_score.score;
                accumulated_score.maximum += matched_score.maximum;
                return twinmeleon::runtime_token_acceptance::accepted;
            },
            [&](std::size_t) noexcept {
                ++reject_cluster_count;
                accumulated_score = snapshot_score;
            },
            [&]() noexcept { ++reject_count; },
            [&]() noexcept { return matched_score; },
            [&](std::size_t) noexcept { return allow_replacement; });
    }
};
} // namespace

void run_runtime_cluster_matcher_tests()
{
    using twinmeleon::runtime_cluster_outcome;
    using twinmeleon::runtime_cluster_state;

    cluster_fixture scored_binding;
    scored_binding.tokens = {1, 2, 3};
    scored_binding.cluster_starts = {true, true, true};
    scored_binding.allow_replacement = scored_binding.scored = true;
    scored_binding.observe(1);
    scored_binding.observe(2, 40);
    scored_binding.observe(9); // Unrelated work outside every declared cluster.
    require(scored_binding.observe(2, 90).outcome == runtime_cluster_outcome::cluster_completed &&
        scored_binding.matcher.binding_replacements() == 1 &&
        scored_binding.begin_count == 1 && scored_binding.reject_count == 0 &&
        scored_binding.accumulated_score.score == 190 &&
        scored_binding.accumulated_score.maximum == 200,
        "A stronger unconsumed binding could not replace a weak one or duplicated its score.");
    scored_binding.observe(2, 90);
    scored_binding.observe(2, 60);
    require(scored_binding.matcher.binding_replacements() == 1 &&
        scored_binding.accumulated_score.score == 190,
        "Equal or weaker bindings displaced the incumbent.");
    require(scored_binding.observe(3).outcome == runtime_cluster_outcome::candidate_completed &&
        scored_binding.accumulated_score.score == 290,
        "The replaced output did not continue to its consumer.");

    cluster_fixture committed = scored_binding;
    committed.matcher.reset();
    committed.matcher.reset_statistics();
    committed.allow_replacement = false;
    committed.observe(1);
    committed.observe(2, 40);
    committed.observe(2, 100);
    require(committed.matcher.binding_replacements() == 0,
        "A committed API binding was rewritten without adapter permission.");

    cluster_fixture contiguous;
    contiguous.tokens = {1, 2, 3, 4};
    contiguous.cluster_starts = {true, true, false, true};
    contiguous.allow_replacement = contiguous.scored = true;
    contiguous.observe(1);
    contiguous.observe(2, 40);
    contiguous.observe(3, 40);
    contiguous.observe(2, 100);
    require(contiguous.matcher.binding_replacements() == 0,
        "A multi-token cluster was split into independently selected tokens.");

    cluster_fixture consumer_first;
    consumer_first.tokens = {1, 2, 2, 3};
    consumer_first.cluster_starts = {true, true, true, true};
    consumer_first.allow_replacement = consumer_first.scored = true;
    consumer_first.observe(1);
    consumer_first.observe(2, 40);
    consumer_first.observe(2, 100);
    require(consumer_first.matcher.next_token() == 3 &&
        consumer_first.matcher.binding_replacements() == 0,
        "Competition stole an action from a valid consumer.");

    int first_resource = 1;
    int continued_resource = 2;
    int excess_resource = 3;
    twinmeleon::runtime_relation_candidates<int *, int *, 2> deferred_resources;
    require(deferred_resources.add(&first_resource) &&
            deferred_resources.add(&continued_resource) &&
            deferred_resources.add(&first_resource) &&
            deferred_resources.count() == 2 &&
            deferred_resources.contains(&continued_resource) &&
            !deferred_resources.add(&excess_resource) &&
            deferred_resources.overflowed(),
        "Deferred resource relation candidates were lost or silently truncated.");
    deferred_resources.clear();
    require(deferred_resources.count() == 0 &&
            !deferred_resources.overflowed() &&
            !deferred_resources.contains(&first_resource),
        "Deferred resource relation candidates survived a match reset.");

    cluster_fixture exact;
    exact.tokens = { 1, 2, 3 };
    exact.cluster_starts = { true, false, false };
    require(
        exact.observe(1).outcome == runtime_cluster_outcome::candidate_started,
        "The shared cluster matcher did not start an exact cluster.");
    require(
        exact.observe(2).outcome == runtime_cluster_outcome::token_advanced,
        "The shared cluster matcher did not advance inside a cluster.");
    require(
        exact.observe(3).outcome == runtime_cluster_outcome::candidate_completed,
        "The shared cluster matcher did not complete an exact cluster.");

    cluster_fixture discrete;
    discrete.tokens = { 1, 2, 3, 4 };
    discrete.cluster_starts = { true, false, true, false };
    discrete.observe(1);
    require(
        discrete.observe(2).outcome == runtime_cluster_outcome::cluster_completed &&
            discrete.matcher.state() == runtime_cluster_state::seeking_next_cluster,
        "The matcher did not preserve the boundary between discrete clusters.");
    for (int unrelated : { 9, 8, 7, 6 })
    {
        require(
            discrete.observe(unrelated).outcome == runtime_cluster_outcome::cluster_search_miss,
            "An action outside all clusters became a matching condition.");
    }
    require(
        discrete.matcher.candidate_rejections() == 0 && discrete.matcher.next_token() == 2,
        "Actions outside the declared clusters became an implicit relation.");
    require(
        discrete.observe(3).outcome == runtime_cluster_outcome::token_advanced,
        "The next independent cluster did not start from its own fingerprint.");
    require(
        discrete.observe(4).outcome == runtime_cluster_outcome::candidate_completed,
        "The independently matched clusters did not complete the candidate.");

    cluster_fixture later_cluster_retry;
    later_cluster_retry.tokens = { 1, 3, 4 };
    later_cluster_retry.cluster_starts = { true, true, false };
    later_cluster_retry.observe(1);
    later_cluster_retry.observe(3);
    require(
        later_cluster_retry.observe(3).outcome ==
                runtime_cluster_outcome::cluster_attempt_restarted &&
            later_cluster_retry.matcher.state() == runtime_cluster_state::matching_cluster &&
            later_cluster_retry.begin_count == 1 &&
            later_cluster_retry.begin_cluster_count == 2 &&
            later_cluster_retry.reject_cluster_count == 1 &&
            later_cluster_retry.reject_count == 0 &&
            later_cluster_retry.matcher.candidate_rejections() == 0 &&
            later_cluster_retry.matcher.cluster_attempt_rejections() == 1,
        "A false start in a later cluster discarded the completed anchor cluster.");
    require(
        later_cluster_retry.observe(4).outcome == runtime_cluster_outcome::candidate_completed,
        "The later cluster did not complete after retrying without the anchor.");

    cluster_fixture restart;
    restart.tokens = { 1, 2 };
    restart.cluster_starts = { true, false };
    restart.observe(1);
    const twinmeleon::runtime_cluster_result restarted = restart.observe(1);
    require(
        restarted.outcome == runtime_cluster_outcome::candidate_restarted &&
            restart.matcher.candidate_starts() == 2 &&
            restart.matcher.candidate_rejections() == 1,
        "An in-cluster mismatch did not restart from the same action.");
    require(
        restart.observe(2).outcome == runtime_cluster_outcome::candidate_completed,
        "The restarted cluster did not complete.");

    cluster_fixture bind_failure;
    bind_failure.tokens = { 1, 2 };
    bind_failure.cluster_starts = { true, false };
    bind_failure.fail_bind_at = 1;
    bind_failure.observe(1);
    require(
        bind_failure.observe(2).outcome == runtime_cluster_outcome::bind_failed &&
            bind_failure.matcher.candidate_rejections() == 1 &&
            bind_failure.matcher.state() == runtime_cluster_state::seeking_candidate,
        "A cluster binding failure did not fail closed.");

    cluster_fixture start_failure;
    start_failure.tokens = { 1, 2 };
    start_failure.cluster_starts = { true, false };
    start_failure.fail_capture_at = 0;
    const twinmeleon::runtime_cluster_result start_result = start_failure.observe(1);
    require(
        start_result.outcome == runtime_cluster_outcome::candidate_start_failed &&
            start_result.acceptance == twinmeleon::runtime_token_acceptance::capture_failed,
        "A first-token capture failure did not reject the cluster candidate explicitly.");
}
