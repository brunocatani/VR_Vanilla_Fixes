#pragma once
#include <cstdint>

namespace vvf {
    // Settled models never traverse again until an actual model/equip event.
    // Texture waits resume on worker publication, not a per-frame scene scan.
    struct PatchSchedule
    {
        bool active = false;
        bool texturesPending = false;
        bool materialUnavailable = false;
        std::uint64_t revision = 0, nextAttempt = 0, deadline = 0;

        void request(std::uint64_t now) { *this = { true, false, false, 0, now, now + 5000 }; }
        bool ready(std::uint64_t now, std::uint64_t completed) const
        {
            return active && now >= nextAttempt &&
                (!texturesPending || completed != revision || materialUnavailable);
        }
        void finish(bool pending, bool unavailable, std::uint64_t now, std::uint64_t completed)
        {
            texturesPending = pending;
            materialUnavailable = unavailable && now < deadline;
            active = pending || materialUnavailable;
            revision = completed;
            nextAttempt = now + 100;
        }
    };
}
