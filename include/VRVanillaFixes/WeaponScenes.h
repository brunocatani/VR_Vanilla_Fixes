#pragma once
#include <cstdint>

namespace vvf::api {
    // Independent of the existing 0x56564601 collision-refresh notification.
    enum class SceneStatus : std::uint32_t {
        Ready, TexturesPending, MaterialUnavailable, Disabled, Rejected
    };
    struct SceneResult {
        SceneStatus status{SceneStatus::Rejected};
        std::uint32_t inspected{};
        std::uint32_t culled{};
    };
    static_assert(sizeof(SceneResult) == 12);

    struct WeaponScenesV1 {
        std::uint32_t size;
        std::uint32_t major;
        std::uint32_t minor;

        // Caller owns a display copy of a weapon's final material composition,
        // retains the NiAVObject root, and serializes access to that graph with
        // its update/render/destruction. May run on that owner's thread. Never
        // pass the live equipped/world model. No pointer is retained; only
        // confirmed invisible leaves acquire permanent culls, until this copy
        // is destroyed. Existing culls and visible materials are preserved.
        // Retry TexturesPending after async alpha work, MaterialUnavailable
        // while scene construction is incomplete. Disabled makes no changes.
        SceneResult (*prepareDisplay)(void* root) noexcept;

        // Any thread, copied form ID only. Call after enabling/moving/rebuilding
        // a real weapon reference, including reuse without an inventory drop.
        // A bounded game-thread job resolves the current reference and 3D.
        void (*referenceChanged)(std::uint32_t reference) noexcept;
    };
    static_assert(sizeof(WeaponScenesV1) == 32);

    // Export: VVF_GetWeaponScenes. Tables live until DLL unload. Exact major,
    // minimum minor and required size are all negotiated; unsupported requests
    // return null. This table is V1.0 and never changes its existing prefix.
    using GetWeaponScenes = const WeaponScenesV1* (*)(std::uint32_t major,
        std::uint32_t minimumMinor, std::uint32_t requiredSize) noexcept;
}
