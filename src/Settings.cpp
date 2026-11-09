#include "Settings.h"

#include <RPS/Settings/Store.h>

#include <Windows.h>
#include <ShlObj.h>
#include <spdlog/spdlog.h>
#include <memory>
#include <stdexcept>

namespace vvf {
    namespace {
        namespace settings = RPS::Settings;

        std::filesystem::path gameDocuments()
        {
            PWSTR documents = nullptr;
            if (FAILED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &documents)))
                throw std::runtime_error("Cannot resolve Documents for VR Vanilla Fixes settings");
            const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(documents, &CoTaskMemFree);
            return std::filesystem::path(owned.get()) / "My Games" / "Fallout4VR";
        }

        // The keys of VR_Vanilla_Fixes.ini, read from its [Fixes] section;
        // both defaulted to 1.
        constexpr settings::LegacyKey kLegacyKeys[] = {
            { "EnableWeaponMaterialVisibility", "Fixes", "WeaponMaterialVisibility", settings::LegacyKind::Value, 0, "1", {}, {}, {}, "Fixes" },
            { "EnableRecoilRecovery", "Fixes", "RecoilRecovery", settings::LegacyKind::Value, 0, "1", {}, {}, {}, "Fixes" },
        };
    }

    Settings loadSettings(std::filesystem::path configDirectory, std::filesystem::path legacyDirectory)
    {
        if (configDirectory.empty() || legacyDirectory.empty()) {
            const auto documents = gameDocuments();
            if (configDirectory.empty()) configDirectory = documents / "Mods_Config" / "VR_Vanilla_Fixes";
            if (legacyDirectory.empty()) legacyDirectory = documents / "VR_Vanilla_Fixes";
        }
        std::filesystem::create_directories(configDirectory);
        const Settings defaults;
        const auto text = [](bool value) { return std::string(value ? "true" : "false"); };
        settings::Store store(
            { configDirectory, "VR Vanilla Fixes", "VR_Vanilla_Fixes.toml", {},
                "## VR_Vanilla_Fixes.toml - VR Vanilla Fixes options\n"
                "## Restart Fallout 4 VR after changing these settings. Each option has its help above it. When the mod\n"
                "## starts it adds new options with their defaults and rewrites its help lines (##). Your own notes are kept\n"
                "## when they start with a single # on the lines above an option.\n",
                {} },
            {
                { "Fixes", "WeaponMaterialVisibility", "01. Fixes",
                    "Hides weapon parts whose material makes them invisible, as flat Fallout 4 does, on equipped weapons,\n"
                    "weapons in the world and the workbench preview.",
                    settings::Group::Player, settings::ValueType::Boolean, text(defaults.weaponMaterialVisibility) },
                { "Fixes", "RecoilRecovery", "01. Fixes", "A weapon whose aim model has a recoil spring of 0, so its aim never recovers after a shot, gets a\n"
                    "spring of 150 on both equipped weapons.",
                    settings::Group::Player, settings::ValueType::Boolean, text(defaults.recoilRecovery) },
            },
            { { legacyDirectory / "VR_Vanilla_Fixes.ini" }, kLegacyKeys });
        store.load(true);
        for (const auto& notice : store.notices()) spdlog::info("{}", notice);
        for (const auto& message : store.messages()) spdlog::warn("{}", message);
        // The old folder held only the INI; remove it once the INI is gone.
        std::error_code ignored;
        if (std::filesystem::is_directory(legacyDirectory, ignored) && std::filesystem::is_empty(legacyDirectory, ignored))
            std::filesystem::remove(legacyDirectory, ignored);

        Settings result;
        result.weaponMaterialVisibility = store.find("Fixes", "WeaponMaterialVisibility")->value == "true";
        result.recoilRecovery = store.find("Fixes", "RecoilRecovery")->value == "true";
        spdlog::info("Settings: path='{}' materialVisibility={} recoilRecovery={} (restart required for changes)",
            store.path(settings::Group::Player).string(), result.weaponMaterialVisibility, result.recoilRecovery);
        return result;
    }
}
