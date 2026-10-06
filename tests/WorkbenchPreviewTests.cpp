#include "WorkbenchPreviewPolicy.h"
#include "WeaponMaterialVisibilityPolicy.h"
#include <cstdio>

namespace {
    bool expect(const char* label, bool value)
    {
        if (!value) std::printf("FAIL: %s\n", label);
        return value;
    }
}
int main()
{
    using namespace vvf::workbench;
    bool ok = true;
    ok &= expect("empty native cache has no selected model", !activeRecordOffset(0));
    ok &= expect("native cache selects its last record", activeRecordOffset(1) == 0 && activeRecordOffset(7) == 0x3C0);
    ok &= expect("invalid native count cannot address outside the cache", !activeRecordOffset(8) && !activeRecordOffset(0xFFFFFFFF));

    PreviewSchedule schedule;
    ok &= expect("first workbench model starts its culling job", schedule.observe(0x10000, 0x123, false, false, 0) && schedule.ready(0, 0));
    schedule.patch.finish(true, false, 0, 0);
    schedule.observe(0x10000, 0x123, false, false, 1000);
    ok &= expect("pending alpha classification does not rescan every frame", !schedule.ready(1000, 0));
    ok &= expect("worker completion wakes the workbench job", schedule.ready(1000, 1));
    schedule.patch.finish(false, false, 1000, 1);
    ok &= expect("rotation without model changes keeps a settled preview idle",
        !schedule.observe(0x10000, 0x123, false, false, 1100) && !schedule.ready(1100, 1));

    ok &= expect("async selection preserves the old owned root until replacement is ready",
        !schedule.observe(0, 0, true, true, 1200) && schedule.root == 0x10000 && !schedule.ready(1200, 1));
    ok &= expect("a replacement model retires the old culls and starts a new job",
        schedule.observe(0x20000, 0x456, false, true, 1300) && schedule.ready(1300, 1));
    schedule.patch.finish(false, false, 1300, 1);
    ok &= expect("native material refresh wakes even the same root and base form",
        !schedule.observe(0x20000, 0x456, false, true, 1400) && schedule.ready(1400, 1));

    using namespace vvf::weapon_material_visibility;
    const auto absent = decideCull(true, false, false);
    const auto installed = decideCull(false, absent.culled, absent.owned);
    ok &= expect("installing a visible attachment restores a previously hidden part", !installed.culled && !installed.owned);
    ok &= expect("unrelated native culls survive material refresh", decideCull(false, true, false).culled);

    schedule.patch.finish(false, false, 1400, 1);
    ok &= expect("returning to a cached selection reprocesses it", schedule.observe(0x10000, 0x123, false, false, 1500) && schedule.ready(1500, 1));
    ok &= expect("losing the active model retires the retained scene", schedule.observe(0, 0, false, false, 1600) && !schedule.ready(1600, 1));
    schedule = {};
    ok &= expect("teardown leaves no work or old model identity", !schedule.root && !schedule.ready(10000, 2));
    return ok ? 0 : 1;
}
