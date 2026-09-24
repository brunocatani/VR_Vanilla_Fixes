#include "WeaponMaterialVisibilityPolicy.h"
#include "WorldWeaponVisibilityEvents.h"
#include "PatchSchedule.h"
#include "LooseWeaponTrace.h"
#include <cstdio>
namespace {
bool expectTrue(const char* label, bool value) { if (!value) std::printf("FAIL: %s\n", label); return value; }
bool expectFalse(const char* label, bool value) { return expectTrue(label, !value); }
}
int main() {
    bool ok = true;
    using namespace vvf::weapon_material_visibility;
    ok &= expectTrue("alpha-test greater rejects fully transparent texture from any weapon",
        zeroAlphaIsInvisible({ 0x1200, 128, true }));
    ok &= expectTrue("normal alpha blend is invisible at zero opacity", zeroAlphaIsInvisible({ 0x00ED, 0, true }));
    ok &= expectFalse("opaque material may use a zero alpha channel", zeroAlphaIsInvisible({ 0, 128, true }));
    ok &= expectFalse("missing alpha property is not absence evidence", zeroAlphaIsInvisible({ 0x1200, 128, false }));
    ok &= expectTrue("BGSM-created rail uses the lighting shader threshold", zeroAlphaIsInvisible({ 0x02EC, 128, true }));
    ok &= expectTrue("lighting alpha test ignores legacy comparison mode", zeroAlphaIsInvisible({ 0x0600, 128, true }));
    ok &= expectFalse("zero threshold is not sufficient culling evidence", zeroAlphaIsInvisible({ 0x0200, 0, true }));
    ok &= expectFalse("premultiplied blending can contribute RGB at zero alpha", zeroAlphaIsInvisible({ 0x00E1, 0, true }));
    const auto hidden = decideCull(true, false, false);
    ok &= expectTrue("absent part acquires a rendering cull", hidden.culled && hidden.owned);
    const auto reasserted = decideCull(true, false, hidden.owned);
    ok &= expectTrue("foreign uncull cannot expose an absent part", reasserted.culled && reasserted.owned);
    const auto installed = decideCull(false, true, hidden.owned);
    ok &= expectFalse("installing attachment restores its rendering", installed.culled || installed.owned);
    const auto originallyHidden = decideCull(true, true, false);
    ok &= expectTrue("engine cull is preserved without claiming ownership", originallyHidden.culled && !originallyHidden.owned);
    const auto restoredNative = decideCull(false, originallyHidden.culled, originallyHidden.owned);
    ok &= expectTrue("material swap does not clear an engine-owned cull", restoredNative.culled && !restoredNative.owned);

    {
        using namespace vvf::world_weapon_material_visibility;
        PendingEvents pending;
        ObjectLoadEvent event;
        ok &= expectFalse("empty world event queue has no work", pending.pop(event));
        // Fill and drain repeatedly to exercise wrapped slots, including a
        // unload immediately following a load for the same reference.
        for (unsigned pass = 0; pass < 3; ++pass) {
            for (std::size_t i = 0; i + 1 < PendingEvents::kCapacity; ++i)
                ok &= pending.push({ static_cast<std::uint32_t>(i / 2 + 1), (i & 1) == 0 });
            ok &= expectFalse("full queue never overwrites pending unload events", pending.push({ 0xFFFF, true }));
            for (std::size_t i = 0; i + 1 < PendingEvents::kCapacity; ++i) {
                if (!pending.pop(event) || event.referenceID != i / 2 + 1 || event.loaded != ((i & 1) == 0)) {
                    ok &= expectTrue("world event order and reference identity survive wrap", false);
                    break;
                }
            }
            ok &= expectFalse("drained queue does not replay old world events", pending.pop(event));
        }
        ok &= pending.push({ 1, true });
        pending.discard();
        ok &= expectFalse("pre-load reset discards old object-load events", pending.pop(event));
        ok &= pending.push({ 2, true });
        ok &= expectTrue("new session can publish after discard", pending.pop(event) && event.referenceID == 2 && event.loaded);
    }

    vvf::PatchSchedule schedule;
    ok &= expectFalse("idle model never schedules a scan", schedule.ready(100, 0));
    schedule.request(100);
    ok &= expectTrue("new model schedules a patch", schedule.ready(100, 0));
    schedule.finish(true, false, 100, 0);
    ok &= expectFalse("pending texture never rescans while worker is unchanged", schedule.ready(10000, 0));
    ok &= expectTrue("worker completion resumes pending model", schedule.ready(10000, 1));
    schedule.finish(false, false, 10000, 1);
    ok &= expectFalse("settled model ignores unrelated texture work forever", schedule.ready(999999, 100));
    schedule.request(10000);
    ok &= expectTrue("new load event wakes a settled model", schedule.ready(10000, 100));
    schedule.finish(false, true, 10000, 100);
    ok &= expectFalse("loading material has bounded retry frequency", schedule.ready(10001, 100));
    ok &= expectTrue("loading material retries after readiness delay", schedule.ready(10100, 100));
    schedule.finish(false, true, 15000, 100);
    ok &= expectFalse("invalid material does not scan forever", schedule.ready(16000, 100));
    vvf::loose_weapon_trace::Schedule audit;
    ok &= expectFalse("unarmed diagnostic never audits a model", audit.due(100));
    audit.arm(100);
    ok &= expectTrue("settled model gets one initial observation", audit.due(100));
    audit.advance();
    ok &= expectFalse("diagnostic does not run each frame", audit.due(101));
    ok &= expectTrue("first delayed observation becomes due", audit.due(1100));
    audit.advance();
    ok &= expectFalse("second observation waits until its deadline", audit.due(1101));
    ok &= expectTrue("last delayed observation becomes due", audit.due(10100));
    audit.advance();
    ok &= expectFalse("diagnostic is permanently idle after its finite observations", audit.due(999999));
    audit.arm(999999);
    ok &= expectFalse("repeated load events cannot create endless diagnostic scans", audit.pending());
    return ok ? 0 : 1;
}
