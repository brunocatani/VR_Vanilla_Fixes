#pragma once
#include "WeaponSceneTraversal.h"
#include <VRVanillaFixes/WeaponScenes.h>

namespace vvf::weapon_material_visibility {
    struct MaterialRead {
        bool hidden;
        bool available;
        bool pending = false;
    };

    // A display copy owns these final flags. It never borrows State's retained
    // world/equipped leaves, whose cleanup would otherwise undo its culls.
    template<class Node, class Inspect, class Cull>
    api::SceneResult prepareDisplay(Node* root, Inspect&& inspect, Cull&& cull)
    {
        if (!root) return {};
        api::SceneResult result{api::SceneStatus::Ready};
        bool pending = false, unavailable = false;
        const auto traversal = weapon_scene::visitScene(root, [&](Node* node) {
            auto* shape = node->IsTriShape();
            if (!shape) return true;
            ++result.inspected;
            const auto material = inspect(shape);
            pending |= material.pending;
            unavailable |= !material.available;
            if (material.available && material.hidden) {
                if (!node->GetAppCulled()) cull(node);
                ++result.culled;
            }
            return true;
        });
        if (traversal.truncated) result.status = api::SceneStatus::Rejected;
        else if (unavailable) result.status = api::SceneStatus::MaterialUnavailable;
        else if (pending) result.status = api::SceneStatus::TexturesPending;
        return result;
    }
}
