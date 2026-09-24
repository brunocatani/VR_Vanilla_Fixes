#include "RecoilRecovery.h"

#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <limits>

namespace {
    bool expect(const char* label, bool value)
    {
        if (!value) std::printf("FAIL: %s\n", label);
        return value;
    }
}

int main()
{
    bool ok = true;
    for (float spring : { 0.0f, -0.0f }) {
        ok &= expect("zero recovery receives the vanilla pistol spring", vvf::recoil_recovery::repairZeroSpring(spring));
        ok &= expect("repaired recovery is 150", spring == 150.0f);
        ok &= expect("recovery correction is idempotent", !vvf::recoil_recovery::repairZeroSpring(spring));
    }
    for (const float authored : { 0.00001f, 1.0f, 100.0f, 150.0f, 300.0f, -1.0f,
             std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN() }) {
        float spring = authored;
        ok &= expect("nonzero or invalid recovery is not replaced", !vvf::recoil_recovery::repairZeroSpring(spring));
        ok &= expect("authored recovery bits are preserved", std::memcmp(&spring, &authored, sizeof(float)) == 0);
    }
    return ok ? 0 : 1;
}
