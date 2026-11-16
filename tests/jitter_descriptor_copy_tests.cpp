#include "../src/backends/reshade/jitter_descriptor_copy.hpp"
#include "../src/backends/reshade/jitter_session_policy.hpp"
#include <array>
#include <cstdlib>
#include <iostream>

void run_jitter_descriptor_copy_tests()
{
    using namespace twinmeleon::detail;
    using reshade::api::buffer_range;
    constexpr std::uint32_t slots = 32;
    using heap = std::array<buffer_range, slots>;
    const auto check = [](bool ok) {
        if (!ok) { std::cerr << "Jitter descriptor copy changed CBV coverage or overlap semantics\n"; std::exit(EXIT_FAILURE); }
    };
    // Dense descriptor arrays provide an independent oracle for the sparse
    // index, including holes which overwrite existing destination CBVs.
    for (std::uint32_t source_heap = 0; source_heap < 2; ++source_heap)
    for (std::uint32_t destination_heap = 0; destination_heap < 2; ++destination_heap)
    for (std::uint32_t source = 0; source < 10; ++source)
    for (std::uint32_t destination = 0; destination < 10; ++destination)
    for (std::uint32_t count : {0U, 1U, 7U, 20U})
    {
        std::array<heap, 2> expected{};
        jitter_descriptor_map descriptors;
        jitter_descriptor_cache indexed;
        for (std::uint32_t h = 0; h < 2; ++h)
        for (std::uint32_t i = 0; i < slots; ++i)
        {
            if ((i + h) % 3 != 0) continue;
            expected[h][i] = {{100U + h * slots + i}, i * 256U, 256U + i};
            descriptors[{h, i}] = expected[h][i];
            indexed.update({h, i}, expected[h][i]);
        }
        heap snapshot = expected[source_heap];
        for (std::uint32_t i = 0; i < count; ++i)
            expected[destination_heap][destination + i] = snapshot[source + i];
        copy_jitter_descriptors(descriptors, {source_heap, source}, {destination_heap, destination}, count);
        indexed.copy({source_heap, source}, {destination_heap, destination}, count);
        for (std::uint32_t h = 0; h < 2; ++h)
        for (std::uint32_t i = 0; i < slots; ++i)
        {
            const auto found = descriptors.find({h, i});
            const auto &value = expected[h][i];
            check((found != descriptors.end()) == (value.buffer.handle != 0));
            if (found != descriptors.end())
                check(found->second.buffer == value.buffer && found->second.offset == value.offset && found->second.size == value.size);
            const auto indexed_found = indexed.values().find({h, i});
            check((indexed_found != indexed.values().end()) == (value.buffer.handle != 0));
            if (indexed_found != indexed.values().end())
                check(indexed_found->second.buffer == value.buffer && indexed_found->second.offset == value.offset && indexed_found->second.size == value.size);
        }
        const reshade::api::resource retired{100U + source_heap * slots + source};
        std::size_t expected_removed = 0;
        for (const auto &item : descriptors) if (item.second.buffer == retired) ++expected_removed;
        check(indexed.destroy_resource(retired) == expected_removed);
        for (const auto &item : descriptors)
            check((indexed.values().find(item.first) != indexed.values().end()) == (item.second.buffer != retired));
        check(indexed.destroy_resource(retired) == 0);
    }
    jitter_descriptor_map null_source;
    null_source[{0, 2}] = {{0}, 64, 128};
    null_source[{1, 12}] = {{42}, 0, 256};
    copy_jitter_descriptors(null_source, {0, 0}, {1, 10}, 4);
    check(null_source.find({1, 12}) == null_source.end());
    check(null_source.find({0, 2}) != null_source.end());
    jitter_descriptor_cache ownership;
    ownership.update({1, 0}, {{42}, 0, 256});
    ownership.update({1, 0}, {{43}, 64, 512});
    check(ownership.destroy_resource({42}) == 0 && ownership.values().size() == 1);
    ownership.copy({1, 0}, {2, 10}, 2);
    ownership.update({1, 0}, {{0}, 0, 0});
    check(ownership.destroy_resource({43}) == 1 && ownership.values().empty());
    // One non-CBV range write invalidates only covered slots, including the
    // reverse resource ownership. Other heaps and end-exclusive slots survive.
    ownership.update({1, 2}, {{42}, 0, 256});
    ownership.update({1, 4}, {{43}, 0, 256});
    ownership.update({2, 2}, {{42}, 0, 256});
    ownership.erase_range({1, 1}, 3);
    check(ownership.values().size() == 2 && !ownership.values().contains({1, 2}));
    check(ownership.destroy_resource({42}) == 1 && ownership.values().contains({1, 4}));
    // Saved preferences and effect-runtime recreation must not rearm observation
    // after startup/disable: descriptors created during that gap are missing.
    twinmeleon::jitter_session_policy disabled;
    disabled.start(false);
    check(!disabled.active() && !disabled.restart_required(false));
    check(disabled.restart_required(true) && !disabled.active());
    twinmeleon::jitter_session_policy enabled;
    enabled.start(true);
    check(enabled.active() && !enabled.restart_required(true));
    enabled.disable();
    check(!enabled.active() && !enabled.restart_required(false));
    check(enabled.restart_required(true));
    enabled.disable();
    check(enabled.restart_required(true));
    twinmeleon::jitter_session_policy next_process;
    next_process.start(true);
    check(next_process.active() && !next_process.restart_required(true));
    std::cout << "Jitter descriptor range copy and startup-only session tests passed\n";
}
