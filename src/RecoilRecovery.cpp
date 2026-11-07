#include "RecoilRecovery.h"
#include "Log.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <type_traits>

namespace vvf::recoil_recovery
{
    namespace
    {
        // The primary weapon and a second weapon held through its own equipped slot.
        constexpr std::size_t kSlots = 2;

        // Keep native memory faults inside this boundary. SEH alone guards the
        // copy: this runs every frame, and a VirtualQuery per read is a kernel
        // call that costs more than the work. A faulting copy returns false.
        bool copyNative(const void* source, void* target, std::size_t size, bool writing = false)
        {
            const auto begin = reinterpret_cast<std::uintptr_t>(writing ? target : source);
            const auto end = begin + size;
            if (!source || !target || !size || begin <= 0x10000 || end < begin) return false;
            __try {
                std::memcpy(target, source, size);
                return true;
            } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
        }

        template <class T>
        bool readValue(const T* address, T& value)
        {
            static_assert(std::is_trivially_copyable_v<T>);
            return copyNative(address, &value, sizeof(T));
        }

        template <std::size_t Size>
        bool matchesCode(const std::uintptr_t rva, const std::array<std::uint8_t, Size>& expected)
        {
            std::array<std::uint8_t, Size> actual{};
            const auto address = REL::Module::get().base() + rva;
            return copyNative(reinterpret_cast<const void*>(address), actual.data(), actual.size()) &&
                actual == expected;
        }

        bool verifyRuntimeLayout()
        {
            // FO4VR 1.2.72: EC2E30/EC3AB0 allocate a private 0xA0 AimModel
            // into EquippedWeaponData+20; EC2FD0 frees it. 834D30 copies the
            // 0x40-byte AMDL data through 2CAC20 and stores its Actor at +88.
            // 834DF0 reads +18 (times +1C when sighted), writes spring+64,
            // then drives the +54 recovery state toward zero through 81D280.
            // These live witnesses guard the new write, not an engine hook.
            static_assert(offsetof(RE::EquippedWeaponData, aimModel) == 0x20);
            static_assert(offsetof(RE::AimModel, aimModelData) == 0);
            static_assert(offsetof(RE::AimModel, actor) == 0x88);
            static_assert(offsetof(RE::BGSAimModel::Data, aimModelRecoilDiminishSpringForce) == 0x18);
            const bool valid =
                matchesCode(0xEC2FE5, std::array<std::uint8_t, 4>{ 0x48, 0x8B, 0x79, 0x20 }) &&
                matchesCode(0x834DAA, std::array<std::uint8_t, 7>{ 0x48, 0x89, 0x9F, 0x88, 0, 0, 0 }) &&
                matchesCode(0x834F69, std::array<std::uint8_t, 10>{ 0xF3, 0x0F, 0x59, 0x4F, 0x18, 0xF3, 0x0F, 0x11, 0x4F, 0x64 });
            if (!valid) spdlog::error("Recoil recovery: VR layout witnesses differ; correction disabled");
            return valid;
        }

        void repairSlot(RE::PlayerCharacter* player, RE::EquippedItem* item, const std::size_t slot) noexcept
        {
            if (!item->item.object || item->item.object->formType != RE::ENUM_FORM_ID::kWEAP || !item->data) return;
            const auto* weapon = static_cast<const RE::TESObjectWEAP*>(item->item.object);
            if (weapon->weaponData.type.get() != RE::WEAPON_TYPE::kGun) return;
            static const bool layoutVerified = verifyRuntimeLayout();
            if (!layoutVerified) return;

            const auto reject = [weapon, slot](const char* stage) {
                VVF_SAMPLE_WARN("Recoil recovery: form={:08X} slot={} rejected at {}", weapon->formID, slot, stage);
            };
            auto* data = static_cast<RE::EquippedWeaponData*>(item->data.get());
            std::uintptr_t vtable{};
            if (!readValue(reinterpret_cast<const std::uintptr_t*>(data), vtable) ||
                vtable != REL::Module::get().base() + 0x2D7FCF8) {
                reject("equipped-data-type");
                return;
            }
            RE::AimModel* aim{};
            if (!readValue(&data->aimModel, aim)) {
                reject("aim-model-pointer");
                return;
            }
            if (!aim) return;
            RE::Actor* owner{};
            if (!readValue(&aim->actor, owner) || owner != player) {
                reject("aim-model-player-owner");
                return;
            }
            float spring{};
            auto* field = &aim->aimModelData.aimModelRecoilDiminishSpringForce;
            if (!readValue(field, spring)) {
                reject("recovery-spring-read");
                return;
            }
            if (!repairZeroSpring(spring)) return;
            // Correct this player's live copy only. No AMDL form, OMOD, save data,
            // or NPC is changed; re-equip/load creates a fresh copy checked here.
            if (!copyNative(&spring, field, sizeof(spring), true)) {
                reject("recovery-spring-write");
                return;
            }
            // Normally once per equipped copy; bound diagnostics if another writer
            // repeatedly resets the same live value.
            static std::array<ULONGLONG, kSlots> nextCorrectionLog{};
            const auto now = GetTickCount64();
            if (now >= nextCorrectionLog[slot]) {
                nextCorrectionLog[slot] = now + 1000;
                spdlog::info("Recoil recovery: form={:08X} slot={} equipped runtime spring corrected 0 -> {}", weapon->formID, slot, spring);
            }
        }
    }

    void repairEquippedWeapon(RE::PlayerCharacter* player) noexcept
    {
        auto* process = player && player->currentProcess ? player->currentProcess->middleHigh : nullptr;
        if (!process) return;
        // Every equipped gun owns its aim model copy: E526A0 takes the slot index
        // and ECC740 reads that slot's EquippedWeaponData+20. A second weapon held
        // in slot 1 fires through its own copy, so its recovery needs the same fix.
        // The list is not ordered by hand, so each entry's own index names its slot.
        if (process->equippedItems.size() > 32) return;
        for (auto& entry : process->equippedItems) {
            const std::size_t slot = entry.equipIndex.index;
            if (slot < kSlots) repairSlot(player, std::addressof(entry), slot);
        }
    }
}
