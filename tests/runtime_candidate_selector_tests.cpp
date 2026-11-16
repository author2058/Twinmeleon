#include "../src/discovery/runtime_candidate_selector.hpp"
#include "../src/discovery/runtime_candidate_competition.hpp"
#include "../src/discovery/runtime_occurrence_resolver.hpp"

#include <array>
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

void run_runtime_candidate_selector_tests()
{
    using namespace twinmeleon;

    // E104: a later sibling in one barrier call wins only before A is locked.
    require(runtime_candidate_wins({92, 100}, {78, 100}) &&
            !runtime_candidate_wins({78, 100}, {92, 100}) &&
            !runtime_candidate_wins({92, 100}, {78, 100},
                {runtime_candidate_phase::provisional,
                    runtime_candidate_phase::provisional,
                    runtime_candidate_tie::keep_earlier, false, true}),
        "Provisional sibling competition ignored score or capture lock.");
    // E109 keeps its established tie-later behavior while an unconsumed A
    // origin is still replaceable. Consuming the identity closes that window.
    const runtime_candidate_competition later = {
        runtime_candidate_phase::provisional, runtime_candidate_phase::provisional,
        runtime_candidate_tie::take_later};
    require(runtime_candidate_wins({8, 10}, {16, 20}, later) &&
            !runtime_candidate_wins({8, 10}, {16, 20},
                {runtime_candidate_phase::provisional,
                    runtime_candidate_phase::provisional,
                    runtime_candidate_tie::take_later, true, false}),
        "Provisional origin tie or resource-identity lock regressed.");
    // E120's later high-scoring start may replace an unfinished candidate,
    // including a replayable scratch A copy; an equal score keeps the first.
    require(runtime_candidate_wins({100, 100}, {65, 100}) &&
            !runtime_candidate_wins({100, 100}, {100, 100}) &&
            !runtime_candidate_wins({100, 100}, {65, 100},
                {runtime_candidate_phase::completed,
                    runtime_candidate_phase::provisional}),
        "A later start displaced an equal or completed occurrence.");
    // E083 ranks only complete pairs; false early starts cannot fill the
    // bounded list, and completed ties retain the lower ordinal.
    const runtime_candidate_competition completed = {
        runtime_candidate_phase::completed, runtime_candidate_phase::completed};
    require(!runtime_candidate_rankable(false, 1920, 1080) &&
            !runtime_candidate_rankable(true, 0, 1080) &&
            runtime_candidate_rankable(true, 1116, 628) &&
            runtime_candidate_wins({95, 100}, {70, 100}, completed) &&
            !runtime_candidate_wins({70, 100}, {95, 100}, completed) &&
            !runtime_candidate_wins({95, 100}, {95, 100}, completed) &&
            runtime_completed_candidate_wins({95, 100}, 3, {95, 100}, 8) &&
            !runtime_completed_candidate_wins({95, 100}, 8, {95, 100}, 3),
        "Completed occurrence ranking or first-on-tie regressed.");

    // The same unfinished-candidate restart is used by D3D11 and D3D12.
    runtime_cluster_matcher matcher;
    const auto feed = [&](std::size_t observed) {
        return matcher.observe(2,
            [](std::size_t) { return true; },
            [observed](std::size_t index) { return index == observed; },
            [] { return true; },
            [](std::size_t) {},
            [](std::size_t) { return runtime_token_acceptance::accepted; },
            [](std::size_t) {},
            [] {});
    };
    require(feed(0).outcome == runtime_cluster_outcome::candidate_started &&
            matcher.state() == runtime_cluster_state::seeking_next_cluster,
        "The shared matcher did not leave its first cluster provisional.");
    bool released_identity = false;
    require(runtime_replace_unfinished_candidate(matcher,
            runtime_candidate_progress_score(1, 2),
            runtime_candidate_progress_score(matcher.next_token(), 2), later,
            [&] { released_identity = true; }) &&
            released_identity && matcher.state() == runtime_cluster_state::seeking_candidate,
        "An equal-progress challenger did not replace the provisional origin.");
    require(feed(0).outcome == runtime_cluster_outcome::candidate_started &&
            feed(1).outcome == runtime_cluster_outcome::candidate_completed &&
            !runtime_replace_unfinished_candidate(matcher, {2, 2}, {1, 2}, later,
                [&] { released_identity = false; }) && released_identity,
        "A complete candidate was restarted or its identity was released.");
    require(runtime_candidate_identity_replaceable(2,
                [](std::size_t) { return false; }) &&
            !runtime_candidate_identity_replaceable(2,
                [](std::size_t index) { return index == 1; }) &&
            !runtime_candidate_wins(runtime_candidate_progress_score(1, 5),
                runtime_candidate_progress_score(2, 5), later),
        "A consumed identity or stronger matched prefix lost its lock.");

    // A false early start does not occupy the completed metadata pool. Both
    // adapters resolve the same set before copying one occurrence next time.
    const auto probe = [](std::uint32_t ordinal, std::uint32_t score) {
        runtime_occurrence_probe value;
        value.ordinal = ordinal;
        value.preferred_score = score;
        value.preferred_maximum = 100;
        value.a_width = 1132;
        value.a_height = 636;
        value.b_width = 1920;
        value.b_height = 1080;
        value.completed = true;
        return value;
    };
    runtime_occurrence_resolver resolver;
    resolver.begin_scope();
    auto incomplete = probe(resolver.begin_candidate(), 100);
    incomplete.completed = false;
    resolver.record_completed(incomplete);
    resolver.record_completed(probe(resolver.begin_candidate(), 70));
    resolver.record_completed(probe(resolver.begin_candidate(), 95));
    require(resolver.snapshot().count == 2 && resolver.discovering() &&
            resolver.finish_scope(true) == runtime_occurrence_scope_result::selected &&
            resolver.selected_ordinal() == 2 && resolver.selected_score() == 95,
        "Completed metadata selection preferred a false start or lower score.");
    resolver.begin_scope();
    require(resolver.observes_start() && !resolver.captures_candidate(0) &&
            resolver.captures_candidate(2) && resolver.captures_candidate(0, true) &&
            !resolver.accepts_completed(0, 94, true) &&
            resolver.accepts_completed(0, 95, true),
        "Ordinal binding and live-score binding do not share the declared policy.");
    resolver.completed();
    require(resolver.finish_scope(true) == runtime_occurrence_scope_result::unchanged,
        "A completed selected scope lost its binding.");

    require(resolver.select(0) && resolver.manual() &&
            !resolver.observes_start() && !resolver.captures_candidate(1, true),
        "Manual selection took effect midway through the old observation scope.");
    resolver.begin_scope();
    resolver.restart_scope(); // replacing GPU surfaces must retain this selection
    require(resolver.manual() && resolver.selected_ordinal() == 1 &&
            resolver.observes_start() && resolver.captures_candidate(1, true) &&
            !resolver.captures_candidate(2, true) &&
            resolver.accepts_completed(1, 10, true) &&
            !resolver.accepts_completed(2, 100, true),
        "Manual preview was overridden by automatic score or surface replacement.");
    resolver.begin_candidate();
    require(resolver.finish_scope(true, true) ==
                runtime_occurrence_scope_result::manual_scope_miss &&
            !resolver.discovering() && resolver.manual() &&
            resolver.snapshot().manual_missed_scopes == 1,
        "A non-target scope silently revoked the user's manual selection.");
    resolver.begin_scope();
    resolver.begin_candidate();
    resolver.begin_candidate();
    require(resolver.finish_scope(false, true) ==
                runtime_occurrence_scope_result::manual_scope_miss && resolver.manual() &&
            resolver.selected_ordinal() == 1 && resolver.snapshot().manual_missed_scopes == 2,
        "A failed or full scope silently revoked the user's manual selection.");
    resolver.begin_scope();
    require(resolver.captures_candidate(1, true) && resolver.accepts_completed(1, 95, true),
        "A missing manual boundary failed to resume when its stream returned.");
    resolver.completed();
    require(resolver.finish_scope(true, true) == runtime_occurrence_scope_result::unchanged &&
            resolver.manual() && resolver.select(runtime_occurrence_resolver::no_ordinal),
        "Only an explicit automatic rescan may leave a recovered manual binding.");
    resolver.begin_scope();
    for (std::uint32_t index = 0; index < 25; ++index)
        resolver.record_completed(probe(resolver.begin_candidate(), index));
    const auto retained = resolver.snapshot();
    require(retained.count == 20 &&
            resolver.finish_scope(true) == runtime_occurrence_scope_result::selected &&
            resolver.selected_score() == 24,
        "The bounded pool truncated before scoring or discarded the best late occurrence.");
    require(resolver.select(runtime_occurrence_resolver::no_ordinal) &&
            resolver.discovering(),
        "Automatic rescan did not clear the session binding.");
    resolver.begin_scope();
    resolver.record_completed(probe(resolver.begin_candidate(), 100));
    require(resolver.finish_scope(false) == runtime_occurrence_scope_result::unchanged &&
            resolver.discovering(),
        "A failed D3D12 Close was treated as a usable completed scope.");
    resolver.begin_scope();
    resolver.record_completed(probe(resolver.begin_candidate(), 100));
    resolver.record_completed(probe(resolver.begin_candidate(), 100));
    require(resolver.finish_scope(true) == runtime_occurrence_scope_result::selected &&
            resolver.selected_ordinal() == 0 && !resolver.select(20),
        "Equal completed scores changed the automatic tie or accepted an invalid slot.");
    resolver.begin_scope();
    resolver.begin_candidate();
    resolver.begin_candidate();
    require(resolver.finish_scope(true) == runtime_occurrence_scope_result::rediscover_full_scope &&
            resolver.discovering(),
        "A full scope without the selected pair failed to restart discovery.");

    // QUBE's recorded stream: a low-score origin stays provisional, a still
    // weaker clear is ignored, then the real 100-score origin replaces it.
    // Selecting that completed item must not change which starts are counted.
    runtime_occurrence_resolver replay_resolver;
    const auto replay_occurrences = [&]() {
        runtime_cluster_matcher replay_matcher;
        replay_resolver.begin_scope();
        std::uint32_t ordinal = 0;
        std::uint32_t origin = 0;
        std::uint32_t score = 0;
        std::uint32_t published_origin = 0;
        std::uint32_t copied_starts = 0;
        struct action { std::uint32_t resource, token, score; };
        const std::array actions = {
            action{48, 0, 93}, action{49, 0, 81}, action{50, 0, 100},
            action{51, 0, 100}, action{50, 1, 100},
        };
        for (const auto &observed : actions)
        {
            if (observed.token == 0 && observed.resource != origin)
                runtime_replace_unfinished_candidate(replay_matcher,
                    {observed.score, 100}, {score, 100}, {}, [&] { origin = 0; });
            const auto result = replay_matcher.observe(2,
                [](std::size_t) { return true; },
                [&](std::size_t token) {
                    return observed.token == token &&
                        (token == 0 || observed.resource == origin);
                },
                [&] {
                    ordinal = replay_resolver.begin_candidate();
                    return replay_resolver.observes_start();
                },
                [](std::size_t) {},
                [&](std::size_t token) {
                    if (token == 0) { origin = observed.resource; score = observed.score; }
                    if (token == 0 && replay_resolver.captures_candidate(ordinal, true))
                        ++copied_starts;
                    return runtime_token_acceptance::accepted;
                },
                [](std::size_t) {},
                [&] { origin = 0; });
            if (result.outcome != runtime_cluster_outcome::candidate_completed)
                continue;
            if (replay_resolver.discovering())
                replay_resolver.record_completed(probe(ordinal, score));
            else if (replay_resolver.accepts_completed(ordinal, score, true))
            {
                published_origin = origin;
                replay_resolver.completed();
            }
        }
        replay_resolver.finish_scope(true, true);
        return std::array{published_origin,
            static_cast<std::uint32_t>(replay_matcher.candidate_starts()), copied_starts};
    };
    replay_occurrences();
    require(replay_resolver.snapshot().count == 1 &&
            replay_resolver.selected_ordinal() == 1 && replay_resolver.select(0),
        "The production matcher did not discover the recorded later complete origin.");
    for (unsigned scope = 0; scope < 2; ++scope)
    {
        const auto replayed = replay_occurrences();
        require(replayed[0] == 50 && replayed[1] == 2 && replayed[2] == 1 &&
                replay_resolver.manual() && replay_resolver.snapshot().manual_missed_scopes == 0,
            "Manual selection changed enumeration, copied an unselected origin or lost its pair.");
    }

    const std::array conditions = {
        runtime_candidate_condition { runtime_condition_mode::required, true, 40 },
        runtime_candidate_condition { runtime_condition_mode::preferred, true, 40 },
        runtime_candidate_condition { runtime_condition_mode::preferred, false, 20 },
        runtime_candidate_condition { runtime_condition_mode::off, false, 100 },
    };
    const runtime_candidate_evaluation evaluated = evaluate_runtime_candidate(conditions);
    require(evaluated.eligible, "A passing required condition did not remain eligible.");
    require(evaluated.score == 80 && evaluated.score_maximum == 100 &&
            evaluated.normalized_score == 80,
        "Runtime candidate weights were not normalized consistently.");

    const std::array required_failure = {
        runtime_candidate_condition { runtime_condition_mode::required, false, 60 },
        runtime_candidate_condition { runtime_condition_mode::preferred, true, 40 },
    };
    require(!evaluate_runtime_candidate(required_failure).eligible,
        "A failed required condition remained eligible.");

    const std::array unique = {
        runtime_candidate_evaluation { true, 100, 100, 100 },
        runtime_candidate_evaluation { true, 70, 100, 70 },
        runtime_candidate_evaluation { false, 100, 100, 100 },
    };
    const runtime_candidate_selection selected = select_runtime_candidate(unique);
    require(selected.selected_candidate == 0 && selected.best_candidate == 0 &&
            selected.runner_up_candidate == 1 && selected.winning_margin == 30 &&
            selected.reason == runtime_candidate_selection_reason::selected,
        "The unique best eligible runtime candidate was not selected.");

    const std::array weak = {
        runtime_candidate_evaluation { true, 40, 100, 40 },
    };
    const runtime_candidate_selection below = select_runtime_candidate(weak);
    require(below.selected_candidate == runtime_candidate_selection::no_candidate &&
            below.best_candidate == 0 &&
            below.reason == runtime_candidate_selection_reason::below_minimum_score,
        "A runtime candidate below the minimum score did not fail closed.");

    const std::array near_tie = {
        runtime_candidate_evaluation { true, 90, 100, 90 },
        runtime_candidate_evaluation { true, 85, 100, 85 },
    };
    runtime_candidate_selection_policy strict_margin;
    strict_margin.minimum_winning_margin = 10;
    const runtime_candidate_selection ambiguous =
        select_runtime_candidate(near_tie, strict_margin);
    require(ambiguous.selected_candidate == runtime_candidate_selection::no_candidate &&
            ambiguous.winning_margin == 5 &&
            ambiguous.reason ==
                runtime_candidate_selection_reason::insufficient_winning_margin,
        "A near-tied runtime candidate pair did not fail closed.");

    const std::array none = {
        runtime_candidate_evaluation { false, 100, 100, 100 },
    };
    require(select_runtime_candidate(none).reason ==
            runtime_candidate_selection_reason::no_eligible_candidate,
        "An all-ineligible candidate set did not report the correct failure reason.");
}
