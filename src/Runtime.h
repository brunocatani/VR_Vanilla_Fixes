#pragma once
#include "Settings.h"
#include <cstdint>
#include <VRVanillaFixes/WeaponScenes.h>
namespace vvf {
    bool install(const Settings& settings);
    void beginSession();
    void endSession();
    void update() noexcept;
    bool acceptsWeaponScenes() noexcept;
    api::SceneResult prepareWeaponDisplay(void* root) noexcept;
    void referenceChanged(std::uint32_t reference) noexcept;
}
