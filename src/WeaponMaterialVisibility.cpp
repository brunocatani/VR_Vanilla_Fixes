#include "WeaponMaterialVisibility.h"
#include "WeaponMaterialVisibilityPolicy.h"
#include "WeaponSceneTraversal.h"
#include "WeaponTextureAlphaCache.h"
#include "Log.h"
#include "LooseWeaponTrace.h"
#include "WeaponDisplayCulling.h"

#include "RE/Bethesda/BSGeometry.h"
#include "RE/NetImmerse/NiNode.h"
#include "RE/NetImmerse/NiTexture.h"
#include "REL/Relocation.h"

#include <cstdint>
#include <cstring>
#include <cmath>

namespace vvf::weapon_material_visibility
{
    namespace
    {
        void setAppCulled(RE::NiAVObject* node, bool culled)
        {
            // VR 141C23380 changes bit 0 at +108, then marks bit 29 on the
            // leaf and its +28 parent chain. BSFadeNode update paths at
            // 1427A8D1C/1427A8DE0 consume that bit to rebuild their geometry
            // arrays (1427A9840); writing bit 0 alone leaves loose models in
            // those cached render lists. Restoration needs the same notification.
            // BSTriShape and BSGeometry both use this function at vslot 30
            // (142E5A238 / 142E597E8). The shared header declares slot 2D,
            // so call the verified VR implementation rather than that declaration.
            static REL::Relocation<void (*)(RE::NiAVObject*, bool)> setCull{ REL::Offset(0x1C23380) };
            setCull(node, culled);
        }

        struct ReadTrace
        {
            std::uintptr_t properties[2]{};
            char propertyTypes[2][64]{};
            std::uintptr_t material{};
            std::uintptr_t diffuse{};
            std::uint64_t shaderFlags{};
            float materialAlpha{};
            char path[260]{};
            char sourcePath[260]{};
            AlphaState alpha{};
            texture_alpha::Result coverage = texture_alpha::Result::Unavailable;
            bool lighting = false;
            unsigned stage = 0;
        };

        template <std::size_t Size>
        bool copyTraceText(char (&target)[Size], const char* source)
        {
            if (!source || reinterpret_cast<std::uintptr_t>(source) < 0x10000) return false;
            std::size_t i = 0;
            for (; i + 1 < Size && source[i]; ++i) target[i] = source[i];
            target[i] = '\0';
            return i != 0 && source[i] == 0;
        }

        bool plausible(const void* pointer)
        {
            const auto address = reinterpret_cast<std::uintptr_t>(pointer);
            return address >= 0x10000 && address < 0x0000800000000000 && (address & 7) == 0;
        }

        void describeDiffuse(const char* material, ReadTrace& out)
        {
            // Renderer diagnostics cannot change the source-material verdict.
            __try {
                const auto* texture = *reinterpret_cast<const RE::NiTexture* const*>(material + 0x38);
                out.diffuse = reinterpret_cast<std::uintptr_t>(texture);
                if (plausible(texture)) copyTraceText(out.path, texture->name.c_str());
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                copyTraceText(out.path, "<unavailable>");
            }
        }

        bool readSource(const char* material, ReadTrace& out)
        {
            __try {
                out.stage = 6;
                // +68 retains the active texture set even when VR substitutes
                // an opaque default texture. 14280C3D0 assigns it; 14280B9F0
                // releases it. Filename +10: 1404AD450 and 1427918A0/8C0.
                const auto* set = *reinterpret_cast<const RE::NiObject* const*>(material + 0x68);
                if (!plausible(set)) return false;
                const auto* rtti = set->GetRTTI();
                if (!plausible(rtti) || !rtti->GetName() || std::strcmp(rtti->GetName(), "BSShaderTextureSet") != 0) return false;
                out.stage = 7;
                const auto* filename = reinterpret_cast<const RE::BSFixedString*>(reinterpret_cast<const char*>(set) + 0x10);
                if (!copyTraceText(out.sourcePath, filename->c_str())) return false;
                out.stage = 0;
                return true;
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                return false;
            }
        }

        // FO4VR 1.2.72 raw witnesses: property material +58 is set by
        // 14278EF20 and read by 1427A6E20; diffuse +38 is read by 1427A6E20
        // and retained/released by 14280B8B0/14280B9F0. NiTexture name +10
        // is constructed/destroyed by 141C24D30/141C24180. The shared lighting
        // material header's +40 diffuse field is NOT the VR layout.
        bool readMaterial(const RE::BSTriShape* shape, ReadTrace& out, bool trace)
        {
            __try {
                out.stage = 1;
                if (!plausible(shape)) return false;
                const auto& properties = shape->GetRuntimeData().properties;
                const char* shader = nullptr;
                for (unsigned index = 0; index < 2; ++index) {
                    auto* property = properties[index].get();
                    if (trace) out.properties[index] = reinterpret_cast<std::uintptr_t>(property);
                    if (!property) continue;
                    out.stage = 2;
                    if (!plausible(property)) return false;
                    auto* rtti = property->GetRTTI();
                    for (unsigned depth = 0; rtti && depth < 16; ++depth, rtti = rtti->GetBaseRTTI()) {
                        if (!plausible(rtti)) return false;
                        const auto* name = rtti->GetName();
                        if (trace && depth == 0) copyTraceText(out.propertyTypes[index], name);
                        if (name && std::strcmp(name, "BSLightingShaderProperty") == 0) {
                            shader = reinterpret_cast<const char*>(property);
                            break;
                        }
                        if (name && std::strcmp(name, "NiAlphaProperty") == 0) {
                            // 1401DA7A0 initializes +28/+2A; alpha setters at
                            // 1401DB5D0 / 1401DB770 update these packed flags.
                            const auto* alpha = reinterpret_cast<const char*>(property);
                            out.alpha = { *reinterpret_cast<const std::uint16_t*>(alpha + 0x28),
                                *reinterpret_cast<const std::uint8_t*>(alpha + 0x2A), true };
                            break;
                        }
                    }
                }
                out.lighting = shader != nullptr;
                if (!shader) { out.stage = 0; return true; }
                out.shaderFlags = *reinterpret_cast<const std::uint64_t*>(shader + 0x30);
                out.stage = 3;
                const auto* material = *reinterpret_cast<const char* const*>(shader + 0x58);
                out.material = reinterpret_cast<std::uintptr_t>(material);
                if (!plausible(material)) return false;
                // Native alpha setter/getter: 1427A7080 / 1427A6FA0.
                out.materialAlpha = *reinterpret_cast<const float*>(material + 0x70);
                if (!std::isfinite(out.materialAlpha) || out.materialAlpha < 0.0f) return false;
                if (trace) describeDiffuse(material, out);
                if (!zeroAlphaIsInvisible(out.alpha) || out.materialAlpha == 0.0f) {
                    // Expose source material evidence even when an opaque/missing
                    // alpha property rejects culling. Diagnostic lookup failure
                    // must not change this material's visibility verdict.
                    if (trace && !readSource(material, out)) copyTraceText(out.sourcePath, "<unavailable>");
                    out.stage = 0;
                    return true;
                }
                return readSource(material, out);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                return false;
            }
        }

        MaterialRead inspect(const RE::BSTriShape* shape, ReadTrace* trace = nullptr)
        {
            ReadTrace local{};
            auto& data = trace ? *trace : local;
            const bool available = readMaterial(shape, data, trace != nullptr);
            if (!available) {
                VVF_SAMPLE_WARN(
                    "Weapon material visibility unavailable: shape={:X} stage={} (shape/property/material/diffuse/path/texture-set/source-path)",
                    reinterpret_cast<std::uintptr_t>(shape), data.stage);
                return { false, false };
            }
            if (!data.lighting || !zeroAlphaIsInvisible(data.alpha)) return { false, true };
            if (data.materialAlpha == 0.0f) return { true, true };
            data.coverage = weapon_texture_alpha::query(data.sourcePath);
            if (data.coverage == texture_alpha::Result::Retry) return {false, false};
            return { data.coverage == texture_alpha::Result::Transparent, true, data.coverage == texture_alpha::Result::Pending };
        }
    }

    UpdateResult State::update(std::span<RE::NiAVObject* const> roots, std::uint32_t weaponFormID, bool traceDetails)
    {
        std::uint64_t rootSignature = 1469598103934665603ull ^ weaponFormID;
        for (const auto* root : roots) {
            rootSignature ^= reinterpret_cast<std::uintptr_t>(root);
            rootSignature *= 1099511628211ull;
        }
        if (rootSignature != _traceRoots) {
            _traceRoots = rootSignature;
            _traceFrame = 0;
            _traceCount = 0;
        }
        if (_traceFrame < 121) ++_traceFrame;
        if (_traceFrame == 120) _traceCount = 0;
        if (traceDetails && (_traceFrame == 1 || _traceFrame == 120)) {
            spdlog::info( "Weapon material trace begin revision=4 form={:08X} roots={} rootKey={:016X} pass={}",
                weaponFormID, roots.size(), rootSignature, _traceFrame == 1 ? "first" : "settled");
        }
        for (std::size_t i = 0; i < _count; ++i) _culled[i].seen = false;
        UpdateResult result;
        auto& changed = result.changed;
        bool truncated = false;
        for (auto* root : roots) {
            const auto traversal = weapon_scene::visitScene(root, [&](RE::NiAVObject* node) {
                auto* shape = node->IsTriShape();
                if (!shape) return true;
                std::size_t index = 0;
                while (index < _count && _culled[index].node.get() != node) ++index;
                const bool tracked = index < _count;
                const bool owned = tracked && _culled[index].owned;
                const auto shapeIdentity = reinterpret_cast<std::uintptr_t>(shape);
                bool traceShape = traceDetails && _traceFrame <= 120 && _traceCount < _tracedShapes.size();
                if (traceShape) {
                    for (std::size_t i = 0; i < _traceCount; ++i) {
                        if (_tracedShapes[i] == shapeIdentity) { traceShape = false; break; }
                    }
                }
                ReadTrace trace{};
                const auto material = inspect(shape, traceShape ? &trace : nullptr);
                result.texturesPending |= material.pending;
                result.materialUnavailable |= !material.available;
                if (traceShape) {
                    _tracedShapes[_traceCount++] = shapeIdentity;
                    spdlog::info(
                        "Weapon material trace shape='{}' node={:X} properties=({:X},'{}';{:X},'{}') lighting={} material={:X} diffuse={:X} path='{}' source='{}' shaderFlags={:016X} materialAlpha={} alphaFlags={:04X} alphaRef={} coverage={} stage={} available={} excluded={} appCulled={} ownedCull={}",
                        node->name.c_str(), shapeIdentity, trace.properties[0], trace.propertyTypes[0],
                        trace.properties[1], trace.propertyTypes[1], trace.lighting, trace.material, trace.diffuse,
                        trace.path, trace.sourcePath, trace.shaderFlags, trace.materialAlpha, trace.alpha.flags,
                        trace.alpha.threshold, static_cast<unsigned>(trace.coverage), trace.stage, material.available,
                        material.hidden, node->GetAppCulled(), owned);
                }
                if (owned && !node->GetAppCulled()) {
                    VVF_SAMPLE_WARN(
                        "Weapon material cull overwritten: shape='{}' node={:X} available={} invisibleMaterial={}",
                        node->name.c_str(), shapeIdentity, material.available, material.hidden);
                }
                if (!material.available) {
                    // A loading/invalid material is not evidence that a formerly
                    // absent part was installed. Keep only our existing cull.
                    if (tracked) {
                        _culled[index].seen = true;
                        if (owned && !node->GetAppCulled()) {
                            setAppCulled(node, true);
                            changed = true;
                        }
                    }
                    return true;
                }
                const bool hidden = material.hidden;
                const bool wasCulled = node->GetAppCulled();
                const auto decision = decideCull(hidden, wasCulled, owned);
                if (hidden && !tracked) {
                    if (_count == _culled.size()) {
                        truncated = true;
                        return true;
                    }
                    _culled[_count++].node.reset(node);
                    changed = true;
                }
                if (hidden || tracked) {
                    _culled[index].seen = hidden;
                    _culled[index].owned = decision.owned;
                }
                if (decision.culled != wasCulled) {
                    setAppCulled(node, decision.culled);
                    // A transition can reset an already tracked leaf without
                    // replacing it. Collision consumers still need this change.
                    changed = true;
                }
                if (hidden != tracked) {
                    spdlog::info( "Weapon material visibility: shape='{}' invisibleMaterial={} culled={}",
                        node->name.c_str(), hidden, decision.culled);
                }
                return true;
            });
            truncated |= traversal.truncated;
        }
        for (std::size_t i = 0; i < _count;) {
            if (_culled[i].seen) { ++i; continue; }
            // Detached graphs remain alive through our reference until this
            // exact flag is restored; no transient raw pointer survives a frame.
            if (_culled[i].owned) setAppCulled(_culled[i].node.get(), false);
            changed = true;
            _culled[i] = std::move(_culled[--_count]);
            _culled[_count] = {};
        }
        if (truncated) {
            VVF_SAMPLE_WARN(
                "Weapon material visibility traversal/cull capacity exhausted; unverified geometry remains visible");
        }
        return result;
    }

    void State::traceLoose(RE::NiAVObject* root, std::uint32_t referenceID, unsigned observation, bool details) const
    {
        std::array<bool, 512> inCurrentGraph{};
        std::size_t geometry = 0, triangles = 0, eligibleUntracked = 0, unavailable = 0;
        std::size_t printed = 0, omitted = 0;
        const auto traversal = weapon_scene::visitScene(root, [&](RE::NiAVObject* node) {
            auto* shape = node->IsTriShape();
            if (!node->IsGeometry() && !shape) return true;
            ++geometry;
            triangles += shape != nullptr;
            std::size_t index = 0;
            while (index < _count && _culled[index].node.get() != node) ++index;
            const bool tracked = index < _count;
            const bool owned = tracked && _culled[index].owned;
            if (tracked) inCurrentGraph[index] = true;
            const bool culled = node->GetAppCulled();
            ReadTrace trace{};
            // readMaterial only copies metadata; unlike inspect(), it cannot
            // enqueue DDS work or change the cache's publication revision.
            const bool available = shape && readMaterial(shape, trace, true);
            const bool eligible = available && trace.lighting && zeroAlphaIsInvisible(trace.alpha);
            eligibleUntracked += eligible && !tracked;
            unavailable += shape && !available;
            if (details || (owned && !culled)) {
                if (printed == loose_weapon_trace::detailLimit) { ++omitted; return true; }
                ++printed;
                const auto* rtti = node->GetRTTI();
                spdlog::info(
                    "Loose visibility geometry: ref={:08X} observation={} name='{}' node={:X} type='{}' parent={:X} triShape={} appCulled={} nodeFlags={:016X} scale={} tracked={} owned={} available={} stage={} lighting={} material={:X} diffuse={:X} source='{}' rendererTexture='{}' alphaProperty={} alphaFlags={:04X} alphaRef={} materialAlpha={} zeroAlphaEligible={} shaderFlags={:016X}",
                    referenceID, observation, node->name.c_str(), reinterpret_cast<std::uintptr_t>(node),
                    rtti ? rtti->GetName() : "<none>", reinterpret_cast<std::uintptr_t>(node->parent), shape != nullptr,
                    culled, node->GetFlags(), node->local.scale, tracked, owned, available, trace.stage, trace.lighting,
                    trace.material, trace.diffuse, trace.sourcePath, trace.path, trace.alpha.present, trace.alpha.flags,
                    trace.alpha.threshold, trace.materialAlpha, eligible, trace.shaderFlags);
            }
            return true;
        });
        std::size_t owned = 0, ownedUnculled = 0, detached = 0;
        for (std::size_t i = 0; i < _count; ++i) {
            const auto& entry = _culled[i];
            const bool culled = entry.node->GetAppCulled();
            owned += entry.owned;
            ownedUnculled += entry.owned && !culled;
            detached += !inCurrentGraph[i];
            if (!inCurrentGraph[i] && printed < loose_weapon_trace::detailLimit) {
                ++printed;
                spdlog::info("Loose visibility detached leaf: ref={:08X} observation={} name='{}' node={:X} parent={:X} appCulled={} owned={}",
                    referenceID, observation, entry.node->name.c_str(), reinterpret_cast<std::uintptr_t>(entry.node.get()),
                    reinterpret_cast<std::uintptr_t>(entry.node->parent), culled, entry.owned);
            }
        }
        spdlog::info(
            "Loose visibility audit: ref={:08X} observation={} nodes={} geometry={} triShapes={} retained={} owned={} ownedUnculled={} detached={} eligibleUntracked={} unavailable={} truncated={} detailsOmitted={}",
            referenceID, observation, traversal.visited, geometry, triangles, _count, owned, ownedUnculled,
            detached, eligibleUntracked, unavailable, traversal.truncated, omitted);
    }

    api::SceneResult prepareDisplay(RE::NiAVObject* root)
    {
        return prepareDisplay(root, [](const RE::BSTriShape* shape) { return inspect(shape); },
            [](RE::NiAVObject* node) { setAppCulled(node, true); });
    }

    void State::clear()
    {
        for (std::size_t i = 0; i < _count; ++i) {
            if (_culled[i].owned) setAppCulled(_culled[i].node.get(), false);
            _culled[i] = {};
        }
        _count = 0;
        _traceCount = 0;
        _traceRoots = 0;
        _traceFrame = 0;
    }
}
