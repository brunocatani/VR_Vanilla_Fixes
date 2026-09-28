#include "WeaponDisplayCulling.h"
#include "ReferenceChanges.h"
#include "PatchSchedule.h"
#include <array>
#include <cstdio>
#include <thread>

namespace {
    bool expect(const char* label, bool value)
    {
        if (!value) std::printf("FAIL: %s\n", label);
        return value;
    }
    struct Node;
    struct Pointer { Node* value{}; Node* get() const { return value; } };
    struct Children {
        std::array<Pointer, 4> slots{};
        std::size_t capacity() const { return slots.size(); }
        const Pointer& operator[](std::size_t i) const { return slots[i]; }
    };
    struct Node {
        bool shape{}, culled{};
        vvf::weapon_material_visibility::MaterialRead material{false, true};
        Children children;
        Node* IsTriShape() { return shape ? this : nullptr; }
        Node* IsNode() { return shape ? nullptr : this; }
        bool GetAppCulled() const { return culled; }
    };
    auto prepare(Node* root)
    {
        return vvf::weapon_material_visibility::prepareDisplay(root,
            [](Node* node) { return node->material; }, [](Node* node) { node->culled = true; });
    }
}

int main()
{
    bool ok = true;
    using vvf::api::SceneStatus;
    Node source{true, false, {false, true, true}};
    Node clone = source;
    Node opaque{true, false, {false, true}};
    Node nativeHidden{true, true, {false, true}};
    Node root;
    root.children.slots = {Pointer{&clone}, Pointer{&opaque}, Pointer{}, Pointer{&nativeHidden}};
    auto result = prepare(&root);
    ok &= expect("a clone captured before the texture verdict remains pending",
        result.status == SceneStatus::TexturesPending && !clone.culled && result.inspected == 3);
    clone.material = {true, true};
    result = prepare(&root);
    ok &= expect("worker completion culls the display independently of its parked source",
        result.status == SceneStatus::Ready && clone.culled && !source.culled && result.culled == 1);
    ok &= expect("opaque geometry and pre-existing culls retain their visibility", !opaque.culled && nativeHidden.culled);
    clone.material = {false, false};
    result = prepare(&root);
    ok &= expect("unavailable material preserves the existing cull and requests a retry",
        clone.culled && result.status == SceneStatus::MaterialUnavailable);
    ok &= expect("missing model is rejected", prepare(static_cast<Node*>(nullptr)).status == SceneStatus::Rejected);
    std::array<Node, 514> deep;
    for (std::size_t i = 0; i + 1 < deep.size(); ++i) deep[i].children.slots[3].value = &deep[i + 1];
    ok &= expect("bounded traversal reports an incomplete display", prepare(deep.data()).status == SceneStatus::Rejected);

    vvf::ReferenceChanges changes;
    std::array<bool, 4> accepted{};
    std::array<std::thread, 4> publishers;
    for (unsigned p = 0; p < publishers.size(); ++p) publishers[p] = std::thread([&, p] {
        accepted[p] = true;
        for (unsigned i = 1; i <= 64; ++i) accepted[p] &= changes.push(p * 64 + i);
    });
    for (auto& publisher : publishers) publisher.join();
    ok &= expect("multiple scene owners can publish without overwriting another reference",
        accepted[0] && accepted[1] && accepted[2] && accepted[3]);
    ok &= expect("full queue requests reconciliation", !changes.push(257));
    ok &= expect("repeated enable notice coalesces even when full", changes.push(1));
    std::array<unsigned, 257> seen{};
    changes.drain([&](std::uint32_t id) { if (id < seen.size()) ++seen[id]; });
    for (unsigned i = 1; i < seen.size(); ++i) ok &= expect("every restored reference is delivered exactly once", seen[i] == 1);
    unsigned extra{};
    changes.drain([&](std::uint32_t) { ++extra; });
    ok &= expect("draining does not replay old scene transitions", extra == 0);

    vvf::PatchSchedule schedule;
    schedule.request(0);
    schedule.finish(false, false, 0, 0);
    changes.push(0xFF004DFF);
    changes.drain([&](std::uint32_t) { schedule.request(1000); });
    ok &= expect("explicit re-enable wakes a settled model without a native drop event", schedule.ready(1000, 0));
    schedule.finish(false, true, 1000, 0);
    ok &= expect("restored reference waits for its replacement 3D", !schedule.ready(1001, 0) && schedule.ready(1100, 0));
    return ok ? 0 : 1;
}
