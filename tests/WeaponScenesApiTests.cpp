#include "Runtime.h"
#include <cstdio>

extern "C" const vvf::api::WeaponScenesV1* VVF_GetWeaponScenes(
    std::uint32_t, std::uint32_t, std::uint32_t) noexcept;

namespace {
    void* receivedRoot{};
    std::uint32_t receivedReference{};
    bool expect(const char* label, bool value)
    {
        if (!value) std::printf("FAIL: %s\n", label);
        return value;
    }
}
// Exercise the production negotiation/table against isolated engine callbacks.
// Loading CommonLib's runtime DLL requires the actual game executable.
namespace vvf {
    api::SceneResult prepareWeaponDisplay(void* root) noexcept
    {
        receivedRoot = root;
        return {api::SceneStatus::TexturesPending, 12, 4};
    }
    void referenceChanged(std::uint32_t reference) noexcept { receivedReference = reference; }
}
int main()
{
    bool ok = true;
    const auto* table = VVF_GetWeaponScenes(1, 0, sizeof(vvf::api::WeaponScenesV1));
    ok &= expect("V1.0 negotiation returns its complete table", table && table->size == sizeof(*table) &&
        table->major == 1 && table->minor == 0 && table->prepareDisplay && table->referenceChanged);
    ok &= expect("unknown major is rejected", !VVF_GetWeaponScenes(2, 0, sizeof(vvf::api::WeaponScenesV1)));
    ok &= expect("newer required minor is rejected", !VVF_GetWeaponScenes(1, 1, sizeof(vvf::api::WeaponScenesV1)));
    ok &= expect("larger required table is rejected", !VVF_GetWeaponScenes(1, 0, sizeof(vvf::api::WeaponScenesV1) + 8));
    ok &= expect("a smaller caller prefix retains the same contract", VVF_GetWeaponScenes(1, 0, 16) == table);
    if (table) {
        unsigned model{};
        const auto result = table->prepareDisplay(&model);
        ok &= expect("display callback preserves the borrowed root and result ABI", receivedRoot == &model &&
            result.status == vvf::api::SceneStatus::TexturesPending && result.inspected == 12 && result.culled == 4);
        table->referenceChanged(0xFF004DFF);
        ok &= expect("restoration callback forwards the exact reference", receivedReference == 0xFF004DFF);
    }
    return ok ? 0 : 1;
}
