#pragma once
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
#include <cstdint>

namespace twinmeleon::downstream_replay {
// A missing replay contract is a supported partial-output condition. Device,
// allocation and state errors continue to use their existing failure path.
struct unsupported_operation : std::runtime_error { using std::runtime_error::runtime_error; };
struct compatibility_status {
    std::uint64_t skipped = 0;
    std::vector<std::string> operations;
    bool partial() const noexcept { return !operations.empty(); }
};
struct compatibility_record {
    std::uint64_t skipped = 0;
    std::set<std::string> operations;
    bool skip(const std::string& operation) { ++skipped;return operations.insert(operation).second; }
    compatibility_status snapshot() const { return {skipped,{operations.begin(),operations.end()}}; }
};
// A native render pass with unsupported semantics must stay intact. The game
// executes it once; supported private processing resumes after EndRenderPass.
inline thread_local unsigned native_only_render_pass = 0;
compatibility_status read_compatibility() noexcept;
}
