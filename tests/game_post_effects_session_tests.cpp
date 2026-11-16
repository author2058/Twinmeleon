#include "../src/backends/reshade/game_post_effects_session.hpp"
#include "../src/backends/reshade/jitter_session_policy.hpp"
#include <cstdlib>
#include <iostream>

namespace {
bool configured = false;
unsigned configure_calls = 0;
void check(bool condition)
{
    if (!condition) {
        std::cerr << "Post-effects startup policy changed the effective replay state\n";
        std::exit(EXIT_FAILURE);
    }
}
}

// Substitute only the replay side effect; exercise the actual product policy.
void twinmeleon::downstream_replay::configure(bool enabled) noexcept
{
    configured = enabled;
    ++configure_calls;
}

int main(int argc, char** argv)
{
    check(argc == 3);
    const bool startup = argv[1][0] == '1';
    const bool output = argv[2][0] == '1';
    namespace session = twinmeleon::game_post_effects_session;
    twinmeleon::jitter_session_policy jitter;
    jitter.start(true);
    session::start(startup,output);
    check(twinmeleon::downstream_replay::retain_cpu_metadata.load()==startup);
    check(configured == (startup && output) && configure_calls == 1);
    check(session::restart_required(true) == !startup);

    // Saved true is reread at both device and effect-runtime initialization.
    session::apply(startup,output);
    session::apply(startup,output);
    check(configured == (startup && output) && configure_calls == 3);
    // Output pauses must preserve continuous metadata, including startup-off
    // audience output. Repeated output toggles never grant missing history.
    session::apply(true,false);
    check(!configured && session::policy.active()==startup);
    check(twinmeleon::downstream_replay::retain_cpu_metadata.load()==startup);
    check(session::restart_required(true)==!startup);
    session::apply(true,true);
    check(configured==startup);
    session::apply(true,false);
    session::apply(true,true);
    check(configured==startup);

    // The post-effects checkbox stops metadata immediately. A saved true or
    // runtime recreation cannot repair the observation gap in this launch.
    session::apply(false);
    check(!configured && !session::restart_required(false));
    check(!session::policy.active());
    check(!twinmeleon::downstream_replay::retain_cpu_metadata.load());
    session::apply(true);
    check(!configured && session::restart_required(true));
    session::apply(true);
    check(!configured && session::restart_required(true));
    check(jitter.active());
    session::apply(true,false);
    check(!configured);
    session::apply(true,true);
    check(!configured && !twinmeleon::downstream_replay::retain_cpu_metadata.load());
    std::cout << "Post-effects startup=" << startup
              << " audience-output=" << output
              << ": standby, output resume, immediate stop and restart policy passed\n";
}
