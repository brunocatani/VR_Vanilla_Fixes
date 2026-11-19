#include "LeveledListSearch.h"
#include "CodePatch.h"

namespace vvf::leveled {
    namespace {
        // The engine's layout, read from its own search (140340360, 14033C300) and list check (140163E00) and the
        // same in CommonLibF4VR: a list's entries at +0x18 (0x18 bytes each, the form first), their count as a byte at
        // +0x29; a leveled actor, item or spell form (types 0x2E, 0x38, 0x55) holds its list at +0x68.
        struct EngineLists
        {
            using Node = RE::TESLeveledList;
            using Form = RE::TESForm;
            static std::size_t count(const Node* list) noexcept { return static_cast<std::uint8_t>(list->baseListCount); }
            static const Form* form(const Node* list, std::size_t i) noexcept { return list->leveledLists[i].form; }
            static const Node* child(const Form* form) noexcept
            {
                switch (static_cast<std::uint8_t>(form->GetFormType())) {
                case 0x2E:
                case 0x38:
                case 0x55:
                    return reinterpret_cast<const Node*>(reinterpret_cast<const std::byte*>(form) + 0x68);
                default:
                    return nullptr;
                }
            }
            static std::uint32_t id(const Form* form) noexcept { return form->GetFormID(); }
        };

        // Thread model: the engine searches on whichever thread runs a pass (the data load pass on the loading
        // thread, the per-weapon passes on a task thread after it). A pass and its lookups run on one thread and the
        // search calls no engine code, so each thread keeps its own scratch and pass state: no shared state, no lock.
        thread_local Scratch   scratch;
        thread_local PassCache pass;

        bool containsForm(const RE::TESLeveledList* list, std::uint32_t formID) noexcept
        {
            return answer<EngineLists>(list, formID, scratch, pass);
        }

        // The weapon value passes: 1403348F0 checks every race and weapon once after the data load (its only caller is
        // 1407F3C20), 1403345E0 computes one weapon's values from the NPCs that carry it. Both return a flag in RAX.
        using Pass = std::uint64_t (*)(void*);
        Pass dataPass = nullptr, weaponPass = nullptr;

        struct PassScope
        {
            PassScope() noexcept { pass.enter(); }
            ~PassScope() { pass.leave(); }
            PassScope(const PassScope&) = delete;
            PassScope& operator=(const PassScope&) = delete;
        };
        std::uint64_t runDataPass(void* self) noexcept
        {
            PassScope scope;
            return dataPass(self);
        }
        std::uint64_t runWeaponPass(void* weapon) noexcept
        {
            PassScope scope;
            return weaponPass(weapon);
        }

        constexpr std::uintptr_t kSearchRva = 0x340360, kDataPassRva = 0x3348F0, kWeaponPassRva = 0x3345E0;
        // mov [rsp+10h],edx; push rbx; push rbp; push rdi; sub rsp,20h; xor ebp,ebp; then the first byte of lea
        constexpr std::array<std::uint8_t, 14> kSearchPrologue{ 0x89, 0x54, 0x24, 0x10, 0x53, 0x55, 0x57,
                                                                0x48, 0x83, 0xEC, 0x20, 0x33, 0xED, 0x48 };
        constexpr std::uintptr_t kDataPassSite = 0x7F3C7A;  // in 1407F3C20
        // 1407F3C20 (synchronous loop), 1407F4950 (task after the data load), 1407F49B0, 1407F49E0, 1407F5320
        constexpr std::array<std::uintptr_t, 5> kWeaponPassSites{ 0x7F3D98, 0x7F498A, 0x7F49BC, 0x7F49E9, 0x7F5359 };
    }

    bool install()
    {
        if (!code::replaceFunction(kSearchRva, kSearchPrologue, reinterpret_cast<const void*>(&containsForm), "Leveled list search")) return false;
        spdlog::info("Leveled list search replaced: each nested list is searched once per lookup");

        // The pass markers only add reuse of answers; without them every lookup still searches correctly.
        bool sitesOk = code::callsTo(kDataPassSite, kDataPassRva);
        for (const auto site : kWeaponPassSites) sitesOk = sitesOk && code::callsTo(site, kWeaponPassRva);
        if (!sitesOk) {
            spdlog::error("Weapon value pass call sites have unexpected code; leveled list answers are not reused within passes");
            return true;
        }
        auto&      trampoline = F4SE::GetTrampoline();
        const auto base = REL::Module::get().base();
        dataPass = reinterpret_cast<Pass>(trampoline.write_call<5>(base + kDataPassSite, &runDataPass));
        for (const auto site : kWeaponPassSites) weaponPass = reinterpret_cast<Pass>(trampoline.write_call<5>(base + site, &runWeaponPass));
        spdlog::info("Weapon value passes marked: leveled list answers are reused within a pass");
        return true;
    }
}
