#include "Settings.h"

#include <Windows.h>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

namespace {
    bool expect(const char* label, bool value)
    {
        if (!value) std::printf("FAIL: %s\n", label);
        return value;
    }
    struct TemporaryIni {
        std::filesystem::path path;
        ~TemporaryIni() { std::error_code error; std::filesystem::remove(path, error); }
        void write(const std::string& text) const
        {
            std::ofstream(path, std::ios::binary) << text;
            WritePrivateProfileStringW(nullptr, nullptr, nullptr, path.c_str());
        }
        std::string read() const
        {
            std::ifstream file(path, std::ios::binary);
            return {std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
        }
    };
}

int main()
{
    wchar_t directory[MAX_PATH]{}, filename[MAX_PATH]{};
    if (!GetTempPathW(MAX_PATH, directory) || !GetTempFileNameW(directory, L"vvf", 0, filename)) return 1;
    const TemporaryIni ini{filename};
    if (!DeleteFileW(filename)) return 1;
    bool ok = true;
    const auto defaults = vvf::loadSettings(ini.path);
    ok &= expect("first run creates an INI with both fixes enabled",
        std::filesystem::exists(ini.path) && defaults.weaponMaterialVisibility && defaults.recoilRecovery);
    for (const bool material : {false, true}) {
        for (const bool recoil : {false, true}) {
            const auto text = std::string("; preserve this comment\n[Unrelated]\nKeep=7\n[Fixes]\nEnableWeaponMaterialVisibility=") +
                (material ? "1" : "0") + "\nEnableRecoilRecovery=" + (recoil ? "1" : "0") + '\n';
            ini.write(text);
            const auto settings = vvf::loadSettings(ini.path);
            ok &= expect("feature switches load independently", settings.weaponMaterialVisibility == material && settings.recoilRecovery == recoil);
            ok &= expect("loading preserves existing file bytes", ini.read() == text);
        }
    }
    ini.write("[Fixes]\nEnableRecoilRecovery=0\n");
    auto settings = vvf::loadSettings(ini.path);
    ok &= expect("missing material key keeps its default without enabling recoil", settings.weaponMaterialVisibility && !settings.recoilRecovery);
    ok &= expect("missing key is not written back", ini.read() == "[Fixes]\nEnableRecoilRecovery=0\n");
    ini.write("[Fixes]\nEnableWeaponMaterialVisibility=0\nEnableRecoilRecovery=invalid\n");
    settings = vvf::loadSettings(ini.path);
    ok &= expect("invalid value uses only that feature's default", !settings.weaponMaterialVisibility && settings.recoilRecovery);
    return ok ? 0 : 1;
}
