#include "F4SEPapyrusFixes.h"

#include "WeaponSceneTraversal.h"

#include <cfloat>
#include <string>
#include <string_view>
#include <vector>

namespace vvf::f4se_papyrus
{
    namespace
    {
        // Engine functions F4SEVR's ApplyMaterialSwap calls. The engine's own per-geometry
        // material reload (142798410) runs the same sequence: construct BSShaderData on the
        // stack, LoadMaterialFile(path, &data, 0) == 0, ApplyMaterialData(&data, geometry,
        // false), destruct. None has an Address Library ID, so the first bytes are checked.
        struct EngineFunction
        {
            std::uintptr_t rva;
            std::array<std::uint8_t, 15> prologue;
        };
        constexpr EngineFunction kShaderDataCtor{ 0x2791C20,
            { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20 } };
        constexpr EngineFunction kShaderDataDtor{ 0x3768E0,
            { 0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57, 0x48, 0x83, 0xEC, 0x20 } };
        constexpr EngineFunction kApplyMaterialData{ 0x27984D0,
            { 0x48, 0x85, 0xD2, 0x0F, 0x84, 0xE8, 0x01, 0x00, 0x00, 0x53, 0x57, 0x41, 0x57, 0x48, 0x83 } };
        constexpr EngineFunction kLoadMaterialFile{ 0x1D1D000,
            { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20 } };
        // BSShaderProperty::ClearRenderPasses (Address Library 1065016). FO4VR draws from render
        // passes cached on the property, so a property whose material changed keeps drawing the
        // old one until they are cleared (the Casio W59 VR port needed the same call for UV edits).
        constexpr EngineFunction kClearRenderPasses{ 0x278EE80,
            { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18 } };

        // BSShaderData: the engine reserves 0x1D0 bytes for it (142798410 frame) and its
        // constructor writes up to +0x1C4; F4SE's flat header says 0x1E0. Reserve more than either.
        constexpr std::size_t kShaderDataBytes = 0x200;

        // FO4VR 1.2.72 layouts, from raw disassembly:
        //  - BSGeometry properties[1] (shader property) +0x178: 142798410 and ApplyMaterialData.
        //  - Lighting shader property material +0x58: ApplyMaterialData's lighting path (142792CC0).
        //  - Lighting material lookup (palette) scale +0xA8: 142792CC0 copies BSShaderData+0x68 there.
        //    F4SE's flat header has it at +0xB8, the same -0x10 shift as the material's other fields.
        constexpr std::ptrdiff_t kLightingMaterial = 0x58;
        constexpr std::ptrdiff_t kLookupScale = 0xA8;

        using ShaderDataCtor = void* (*)(void*);
        using ShaderDataDtor = void (*)(void*);
        using LoadMaterialFile = std::uint32_t (*)(const char*, void*, std::uint32_t);
        using ApplyMaterialData = void (*)(void*, RE::BSGeometry*, bool);
        using ClearRenderPasses = void (*)(RE::NiProperty*);

        using RemapData = RE::BSScript::structure_wrapper<"MatSwap", "RemapData">;

        bool s_engineCodeVerified = false;

        bool codeMatches(const EngineFunction& a_function)
        {
            const auto* live = reinterpret_cast<const std::uint8_t*>(REL::Module::get().base() + a_function.rva);
            return std::memcmp(live, a_function.prologue.data(), a_function.prologue.size()) == 0;
        }

        template <class F>
        F engine(const EngineFunction& a_function)
        {
            return reinterpret_cast<F>(REL::Module::get().base() + a_function.rva);
        }

        bool isA(const RE::NiObject* a_object, std::string_view a_type)
        {
            for (auto* rtti = a_object ? a_object->GetRTTI() : nullptr; rtti; rtti = rtti->GetBaseRTTI()) {
                if (const auto* name = rtti->GetName(); name && a_type == name) {
                    return true;
                }
            }
            return false;
        }

        RE::NiProperty* shaderPropertyOf(RE::BSGeometry* a_geometry)
        {
            auto* property = a_geometry->GetRuntimeData().properties[1].get();
            return isA(property, "BSShaderProperty") ? property : nullptr;
        }

        float* lookupScaleOf(RE::NiProperty* a_property)
        {
            if (!isA(a_property, "BSLightingShaderProperty")) {
                return nullptr;
            }
            auto* material = *reinterpret_cast<char**>(reinterpret_cast<char*>(a_property) + kLightingMaterial);
            return material ? reinterpret_cast<float*>(material + kLookupScale) : nullptr;
        }

        // F4SE's normalization: collapse slash runs to one backslash, drop a leading backslash,
        // then drop everything up to and including the first "materials\" (any case).
        std::string materialKey(std::string_view a_path)
        {
            std::string key;
            key.reserve(a_path.size());
            for (const char c : a_path) {
                if (c == '/' || c == '\\') {
                    if (key.empty() || key.back() != '\\') {
                        key.push_back('\\');
                    }
                } else {
                    key.push_back(c);
                }
            }
            if (!key.empty() && key.front() == '\\') {
                key.erase(0, 1);
            }
            constexpr std::string_view kMaterials = "materials\\";
            std::string lower(key);
            std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (const auto at = lower.find(kMaterials); at != std::string::npos) {
                key.erase(0, at + kMaterials.size());
            }
            return key;
        }

        struct Applied
        {
            RE::BSFixedString source;
            RE::BSFixedString target;
            float previousColorIndex;
        };

        // Applies a_swap's entries to every geometry under a_root whose shader material path is
        // a swap source. Returns false when the traversal hit its node bound.
        bool applyToTree(RE::NiAVObject* a_root, RE::BGSMaterialSwap& a_swap, bool a_rename, std::vector<Applied>& a_applied)
        {
            const auto traversal = weapon_scene::visitScene(a_root, [&](RE::NiAVObject* node) {
                auto* geometry = node->IsGeometry();
                if (!geometry) {
                    return true;
                }
                auto* property = shaderPropertyOf(geometry);
                if (!property || property->name.empty()) {
                    return true;
                }
                const auto entry = a_swap.swapMap.find(RE::BSFixedString(materialKey(property->name.c_str())));
                if (entry == a_swap.swapMap.end()) {
                    return true;
                }
                const auto* previousScale = lookupScaleOf(property);
                const float previousColorIndex = previousScale ? *previousScale : FLT_MAX;

                const std::string materialPath = std::string("Materials\\") + entry->second.swapMaterial.c_str();
                alignas(16) std::array<std::byte, kShaderDataBytes> shaderData{};
                engine<ShaderDataCtor>(kShaderDataCtor)(shaderData.data());
                if (engine<LoadMaterialFile>(kLoadMaterialFile)(materialPath.c_str(), shaderData.data(), 0) == 0) {
                    engine<ApplyMaterialData>(kApplyMaterialData)(shaderData.data(), geometry, false);
                }
                engine<ShaderDataDtor>(kShaderDataDtor)(shaderData.data());

                // ApplyMaterialData keeps the property unless the shader type changes.
                if (auto* applied = shaderPropertyOf(geometry)) {
                    engine<ClearRenderPasses>(kClearRenderPasses)(applied);
                    if (a_rename) {
                        applied->name = RE::BSFixedString(materialPath);
                    }
                    if (entry->second.colorRemappingIndex != FLT_MAX) {
                        if (auto* scale = lookupScaleOf(applied)) {
                            *scale = entry->second.colorRemappingIndex;
                        }
                    }
                }
                if (std::ranges::none_of(a_applied, [&](const Applied& a) { return a.source == entry->first; })) {
                    a_applied.push_back({ entry->first, entry->second.swapMaterial, previousColorIndex });
                }
                return true;
            });
            return !traversal.truncated;
        }

        // Main thread only: ApplyMaterialData and ClearRenderPasses return the geometry's render
        // passes to the engine's pool, and the render thread may still be replaying them.
        std::vector<RemapData> swapMaterials(RE::TESObjectREFR* reference, RE::BGSMaterialSwap* a_swap, bool a_rename)
        {
            std::vector<RemapData> result;
            if (!reference || !a_swap) {
                return result;
            }
            RE::NiAVObject* roots[]{ reference->Get3D(false), reference->Get3D(true) };
            const int rootCount = roots[0] == roots[1] ? 1 : 2;
            std::vector<Applied> applied;
            bool complete = true;
            for (int i = 0; i < rootCount; ++i) {
                if (roots[i]) {
                    complete = applyToTree(roots[i], *a_swap, a_rename, applied) && complete;
                }
            }
            if (!complete) {
                static bool warned = false;
                if (!std::exchange(warned, true)) {
                    spdlog::warn("ApplyMaterialSwap on {:08X}: scene larger than the traversal bound; some geometry was not swapped",
                        reference->GetFormID());
                }
            }
            result.reserve(applied.size());
            for (const auto& swap : applied) {
                RemapData data;
                data.insert("source", std::string(swap.target.c_str()));
                data.insert("target", std::string(swap.source.c_str()));
                data.insert("colorIndex", swap.previousColorIndex);
                result.push_back(std::move(data));
            }
            return result;
        }

        // ObjectReference.ApplyMaterialSwap(MatSwap akSwap, bool abRenameMaterial = false) -> MatSwap:RemapData[]
        // F4SE semantics: swap the materials of the reference's third- and first-person 3D, and
        // return the reverse mapping (target -> source, with each material's previous color index).
        // Latent, as F4SE's own version: the VM calls natives on job threads that run while the
        // render thread replays the frame's passes, and a pass freed there was drawn freed (the
        // RenderPassArray::Clear and pass-draw crashes on wand HUD and face geometry). The swap runs
        // as an F4SE task on the main thread and its result returns to the waiting script.
        std::vector<RemapData> applyMaterialSwap(RE::BSScript::IVirtualMachine& a_vm, std::uint32_t a_stackID,
            RE::GameScript::RefrOrInventoryObj a_self, RE::BGSMaterialSwap* a_swap, bool a_rename)
        {
            static bool announced = false;
            if (!std::exchange(announced, true)) {
                spdlog::info("ObjectReference.ApplyMaterialSwap served by VR Vanilla Fixes");
            }
            auto* reference = a_self.Reference() ? a_self.Reference() : a_self.Container();
            const auto handle = reference ? reference->GetHandle() : RE::ObjectRefHandle{};
            F4SE::GetTaskInterface()->AddTask([vm = &a_vm, a_stackID, handle, a_swap, a_rename] {
                const auto target = handle.get();
                RE::BSScript::Variable value;
                RE::BSScript::PackVariable(value, swapMaterials(target.get(), a_swap, a_rename));
                vm->ReturnFromLatent(a_stackID, value);
            });
            return {};
        }
    }

    bool verifyEngineCode()
    {
        const EngineFunction* functions[]{ &kShaderDataCtor, &kShaderDataDtor, &kApplyMaterialData, &kLoadMaterialFile, &kClearRenderPasses };
        s_engineCodeVerified = true;
        for (const auto* function : functions) {
            if (!codeMatches(*function)) {
                spdlog::error("Engine code at {:X} differs; F4SE ApplyMaterialSwap is not replaced", function->rva);
                s_engineCodeVerified = false;
            }
        }
        return s_engineCodeVerified;
    }

    bool bind(RE::BSScript::IVirtualMachine* a_vm)
    {
        if (!a_vm || !s_engineCodeVerified) {
            return true;
        }
        if (!F4SE::GetTaskInterface()) {
            spdlog::error("F4SE task interface unavailable; F4SE ApplyMaterialSwap is not replaced");
            return true;
        }
        a_vm->BindNativeMethod("ObjectReference", "ApplyMaterialSwap", applyMaterialSwap, false, true);
        spdlog::info("Replaced F4SE ObjectReference.ApplyMaterialSwap with the VR layout version");
        return true;
    }
}
