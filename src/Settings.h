#pragma once

#include <filesystem>

namespace vvf {
    struct Settings {
        bool weaponMaterialVisibility = true;
        bool recoilRecovery = true;
    };

    // Read once at startup from Mods_Config\VR_Vanilla_Fixes\VR_Vanilla_Fixes.toml
    // under configDirectory, through RPS Framework's settings store. The first
    // start migrates VR_Vanilla_Fixes.ini from the folder earlier versions used
    // (legacyDirectory), deletes it, and removes that folder once it is empty.
    // Empty paths resolve the user's Documents folder.
    Settings loadSettings(std::filesystem::path configDirectory = {}, std::filesystem::path legacyDirectory = {});
}
