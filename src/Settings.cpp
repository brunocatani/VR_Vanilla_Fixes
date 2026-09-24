#include "Settings.h"

#include <Windows.h>
#include <ShlObj.h>
#include <spdlog/spdlog.h>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace vvf {
    Settings loadSettings(std::filesystem::path path)
    {
        Settings settings;
        if (path.empty()) {
            PWSTR documents = nullptr;
            if (FAILED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &documents)))
                throw std::runtime_error("Cannot resolve Documents for VR Vanilla Fixes settings");
            const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> ownedDocuments(documents, &CoTaskMemFree);
            path = ownedDocuments.get();
            path /= "My Games/Fallout4VR/VR_Vanilla_Fixes/VR_Vanilla_Fixes.ini";
        }
        if (!std::filesystem::exists(path)) {
            std::filesystem::create_directories(path.parent_path());
            std::ofstream file(path);
            file << "; Set a feature to 0 to disable it, or 1 to enable it.\n"
                    "; Restart Fallout 4 VR after changing these settings.\n"
                    "[Fixes]\nEnableWeaponMaterialVisibility=" << settings.weaponMaterialVisibility <<
                    "\nEnableRecoilRecovery=" << settings.recoilRecovery << '\n';
            file.close();
            if (!file) throw std::runtime_error("Cannot create VR Vanilla Fixes settings");
        }
        // Existing files, including missing keys and unrelated entries, are
        // never rewritten. Missing keys retain the compiled enabled defaults.
        if (!std::ifstream(path).good()) throw std::runtime_error("Cannot read VR Vanilla Fixes settings");
        const auto read = [&path](const wchar_t* key, const char* name, bool fallback) {
            wchar_t buffer[32]{};
            GetPrivateProfileStringW(L"Fixes", key, L"", buffer, static_cast<DWORD>(std::size(buffer)), path.c_str());
            const std::wstring_view value{buffer};
            if (value == L"0") return false;
            if (value == L"1") return true;
            if (!value.empty()) spdlog::warn("Invalid {} value; expected 0 or 1, using {}", name, fallback ? 1 : 0);
            return fallback;
        };
        settings.weaponMaterialVisibility = read(L"EnableWeaponMaterialVisibility", "EnableWeaponMaterialVisibility", settings.weaponMaterialVisibility);
        settings.recoilRecovery = read(L"EnableRecoilRecovery", "EnableRecoilRecovery", settings.recoilRecovery);
        spdlog::info("Settings: path='{}' materialVisibility={} recoilRecovery={} (restart required for changes)",
            path.string(), settings.weaponMaterialVisibility, settings.recoilRecovery);
        return settings;
    }
}
