#pragma once

#include "RE/NetImmerse/NiAVObject.h"
#include "RE/NetImmerse/NiSmartPointer.h"

#include <array>
#include <cstdint>
#include <span>
#include <VRVanillaFixes/WeaponScenes.h>

namespace RE { class BSTriShape; }

namespace vvf::weapon_material_visibility
{
    [[nodiscard]] api::SceneResult prepareDisplay(RE::NiAVObject* root);
    struct UpdateResult
    {
        bool changed = false;
        bool texturesPending = false;
        bool materialUnavailable = false;
    };

    // Updated with a live weapon scene on the game thread. Equipped and loose
    // references share one material rule; collision consumers are notified.
    // Strong references keep hidden shapes alive until restoration.
    class State
    {
    public:
        [[nodiscard]] UpdateResult update(std::span<RE::NiAVObject* const> roots, std::uint32_t weaponFormID, bool traceDetails = false);
        // Diagnostic only: inspect the current graph and retained cull leaves
        // without changing flags, patch scheduling, or the texture cache.
        void traceLoose(RE::NiAVObject* root, std::uint32_t referenceID, unsigned observation, bool details) const;
        void clear();

    private:
        struct Entry
        {
            RE::NiPointer<RE::NiAVObject> node;
            bool seen = false;
            bool owned = false;
        };
        std::array<Entry, 512> _culled{};
        std::size_t _count = 0;
        // Bounded first/settled snapshots for each equipped root set. Numeric
        // identities are used only for trace deduplication, never dereferenced.
        std::array<std::uintptr_t, 512> _tracedShapes{};
        std::size_t _traceCount = 0;
        std::uint64_t _traceRoots = 0;
        unsigned _traceFrame = 0;
    };
}
