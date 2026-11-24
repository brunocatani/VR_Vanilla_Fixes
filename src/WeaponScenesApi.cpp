#include "Runtime.h"

namespace {
    const vvf::api::WeaponScenesV1 table{sizeof(table), vvf::api::kMajor, vvf::api::kMinor, vvf::prepareWeaponDisplay, vvf::referenceChanged};
}

extern "C" __declspec(dllexport) const vvf::api::WeaponScenesV1* VVF_GetWeaponScenes(
    std::uint32_t major, std::uint32_t minimumMinor, std::uint32_t requiredSize) noexcept
{
    return major == table.major && minimumMinor <= table.minor && requiredSize <= table.size ? &table : nullptr;
}
