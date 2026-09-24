#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

#ifndef VVF_TRACE_LOOSE_WEAPONS
#define VVF_TRACE_LOOSE_WEAPONS 0
#endif

namespace vvf::loose_weapon_trace {
    inline constexpr bool enabled = VVF_TRACE_LOOSE_WEAPONS != 0;
    inline constexpr std::size_t referenceLimit = 64;
    inline constexpr std::size_t detailLimit = 96;

    // Read-only observations after patch work settles. Repeated load notifications
    // cannot rearm it. A real drop can start a new trace, within the session cap.
    // No diagnostic can restart the material patch job or reassert a cull.
    struct Schedule {
        static constexpr std::array<std::uint64_t, 3> delays{ 0, 1000, 10000 };
        bool started = false;
        std::uint64_t settledAt = 0;
        std::size_t next = 0;
        void arm(std::uint64_t now)
        {
            if (!started) { started = true; settledAt = now; }
        }
        bool pending() const { return started && next < delays.size(); }
        bool due(std::uint64_t now) const { return pending() && now >= settledAt + delays[next]; }
        void advance() { if (pending()) ++next; }
    };
}
