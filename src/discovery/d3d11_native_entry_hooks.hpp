#pragma once

#include "../../third_party/reshade/deps/minhook/include/MinHook.h"

#include <algorithm>
#include <array>
#include <mutex>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace twinmeleon::d3d11_native_diagnostic
{
// Function entry hooks survive D3D11's in-place context table rewrites. Each
// observed implementation has its own trampoline: protected and unprotected
// wrappers must never forward to an unrelated context-table implementation.
inline thread_local void *current_trampoline = nullptr;
inline thread_local unsigned int entry_depth = 0;
inline std::mutex installation_mutex;
inline bool initialized = false;
inline std::vector<void (*)()> route_resets;

inline bool checked(MH_STATUS status, const char *operation, std::string &error)
{
    if (status == MH_OK)
        return true;
    error = std::string(operation) + ": " + MH_StatusToString(status);
    return false;
}

template <typename Function>
Function original_entry(Function legacy_original) noexcept
{
    return current_trampoline != nullptr
        ? reinterpret_cast<Function>(current_trampoline) : legacy_original;
}

template <auto Callback, typename Function = decltype(Callback)>
struct entry_route;

template <auto Callback, typename Return, typename... Arguments>
struct entry_route<Callback, Return(STDMETHODCALLTYPE *)(Arguments...)>
{
    using function = Return(STDMETHODCALLTYPE *)(Arguments...);
    // Three implementations were observed on the test runtime. Eight is a
    // diagnostic thunk-table capacity, not a matcher limit or assumed API
    // guarantee. An unseen ninth variant reports failure; it is never routed
    // to an incorrect trampoline or silently treated as complete coverage.
    static constexpr std::size_t capacity = 8;
    static inline std::array<void *, capacity> targets = {};
    static inline std::array<function, capacity> trampolines = {};
    static inline std::size_t count = 0;

    template <std::size_t Variant>
    static Return STDMETHODCALLTYPE relay(Arguments... arguments)
    {
        struct restore_entry
        {
            void *previous = current_trampoline;
            bool outer = entry_depth++ == 0;
            ~restore_entry() { --entry_depth; current_trampoline = previous; }
        } scope;
        current_trampoline = reinterpret_cast<void *>(trampolines[Variant]);
        // A protected runtime wrapper can call an unprotected implementation.
        // Observe only the outer API operation, but forward both exactly once.
        if (scope.outer)
            return Callback(arguments...);
        else
            return trampolines[Variant](arguments...);
    }

    template <std::size_t... Indices>
    static constexpr auto relays(std::index_sequence<Indices...>)
    {
        return std::array<function, capacity>{&relay<Indices>...};
    }

    static void reset()
    {
        targets.fill(nullptr);
        trampolines.fill(nullptr);
        count = 0;
    }

    static bool contains(void *target) noexcept
    {
        return std::find(targets.begin(), targets.begin() + count, target) != targets.begin() + count;
    }

    static bool install(void *target, function &legacy_original, std::string &error)
    {
        if (contains(target))
            return true;
        if (count == capacity)
        {
            error = "D3D11 native diagnostic implementation capacity exceeded (8 variants).";
            return false;
        }
        static constexpr auto adapters = relays(std::make_index_sequence<capacity>{});
        void *trampoline = nullptr;
        if (!checked(MH_CreateHook(target, reinterpret_cast<void *>(adapters[count]),
                &trampoline), "MH_CreateHook", error))
            return false;
        if (count == 0)
            route_resets.push_back(&reset);
        targets[count] = target;
        trampolines[count++] = reinterpret_cast<function>(trampoline);
        if (legacy_original == nullptr)
            legacy_original = reinterpret_cast<function>(target);
        return checked(MH_QueueEnableHook(target), "MH_QueueEnableHook", error);
    }
};

inline bool begin(std::string &error)
{
    if (initialized)
        return true;
    initialized = checked(MH_Initialize(), "MH_Initialize", error);
    return initialized;
}

inline bool apply(std::string &error)
{
    return checked(MH_ApplyQueued(), "MH_ApplyQueued", error);
}

inline bool stop(std::string &error)
{
    if (!initialized)
        return true;
    if (!checked(MH_Uninitialize(), "MH_Uninitialize", error))
        return false;
    for (auto reset : route_resets)
        reset();
    route_resets.clear();
    initialized = false;
    return true;
}
} // namespace twinmeleon::d3d11_native_diagnostic
