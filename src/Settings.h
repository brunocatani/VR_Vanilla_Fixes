#pragma once

#include <filesystem>

namespace vvf {
    struct Settings {
        bool weaponMaterialVisibility = true;
        bool recoilRecovery = true;
    };

    // Read once at startup. An empty path resolves the user's Documents folder.
    Settings loadSettings(std::filesystem::path path = {});
}
