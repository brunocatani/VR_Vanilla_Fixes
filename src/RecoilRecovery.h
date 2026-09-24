#pragma once

namespace RE { class PlayerCharacter; }

namespace vvf::recoil_recovery
{
    // Exact zero only: weak but nonzero springs remain authored values.
    inline constexpr bool repairZeroSpring(float& spring) noexcept
    {
        if (spring != 0.0f) return false;
        spring = 150.0f;
        return true;
    }

    // Called on the existing standalone game-thread update. No engine pointer
    // survives the call; the engine owns and destroys the corrected runtime copy.
    void repairEquippedWeapon(RE::PlayerCharacter* player) noexcept;
}
