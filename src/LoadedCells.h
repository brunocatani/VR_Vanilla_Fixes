#pragma once
#include <RE/Fallout.h>
#include <array>

namespace vvf {
    struct LoadedCells
    {
        std::array<std::uint32_t, 256> ids{};
        std::size_t count = 0, cursor = 0, referenceCursor = 0;
        bool active = false;
        // One catch-up sweep after save load; new models arrive via load events.
        bool capture();
        bool next(std::array<RE::NiPointer<RE::TESObjectREFR>, 256>& references, std::size_t& count);
    };
}
