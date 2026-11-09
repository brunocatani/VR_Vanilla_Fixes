#include "Settings.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

namespace {
    namespace fs = std::filesystem;
    bool expect(const char* label, bool value)
    {
        if (!value) std::printf("FAIL: %s\n", label);
        return value;
    }
    void write(const fs::path& path, const std::string& text) { std::ofstream(path, std::ios::binary) << text; }
    std::string read(const fs::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        return {std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
    }
}

int main()
{
    // Fixtures stay with the test build, never in the system temporary directory.
    const fs::path root(VVF_SETTINGS_TEST_DIR);
    std::error_code ignored;
    fs::remove_all(root, ignored);
    const auto config = root / "Mods_Config" / "VR_Vanilla_Fixes", legacy = root / "VR_Vanilla_Fixes";
    const auto toml = config / "VR_Vanilla_Fixes.toml";
    bool ok = true;

    const auto defaults = vvf::loadSettings(config, legacy);
    ok &= expect("first run creates the TOML file with both fixes enabled",
        fs::exists(toml) && defaults.weaponMaterialVisibility && defaults.recoilRecovery);
    for (const bool material : {false, true}) {
        for (const bool recoil : {false, true}) {
            write(toml, std::string("[Fixes]\n# my note\nWeaponMaterialVisibility = ") + (material ? "true" : "false") +
                "\nRecoilRecovery = " + (recoil ? "true" : "false") + '\n');
            const auto settings = vvf::loadSettings(config, legacy);
            ok &= expect("feature switches load independently", settings.weaponMaterialVisibility == material && settings.recoilRecovery == recoil);
            ok &= expect("a player note is kept", read(toml).find("# my note\nWeaponMaterialVisibility") != std::string::npos);
        }
    }
    write(toml, "[Fixes]\nRecoilRecovery = false\nWeaponMaterialVisibility = 'no'\n");
    auto settings = vvf::loadSettings(config, legacy);
    ok &= expect("a wrong-type value keeps only that feature's default", settings.weaponMaterialVisibility && !settings.recoilRecovery);

    // Upgrade: the old INI in its old folder carries over; the INI and its folder go.
    fs::remove(toml);
    fs::create_directories(legacy);
    write(legacy / "VR_Vanilla_Fixes.ini", "; Set a feature to 0 to disable it, or 1 to enable it.\r\n[Fixes]\r\n"
        "EnableWeaponMaterialVisibility=1\r\nEnableRecoilRecovery=0\r\n");
    settings = vvf::loadSettings(config, legacy);
    ok &= expect("a disabled fix carries over and an enabled one keeps its default",
        settings.weaponMaterialVisibility && !settings.recoilRecovery);
    ok &= expect("the old INI and its folder are removed", !fs::exists(legacy));
    ok &= expect("the carried value is in the TOML file", read(toml).find("RecoilRecovery = false") != std::string::npos);

    fs::remove_all(root, ignored);
    return ok ? 0 : 1;
}
