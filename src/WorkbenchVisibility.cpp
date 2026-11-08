#include "WorkbenchVisibility.h"
#include "WorkbenchPreviewPolicy.h"
#include "WeaponMaterialVisibility.h"
#include "WeaponTextureAlphaCache.h"
#include "Log.h"
#include <cstring>
#include <RPS/Runtime/HookChain.h>

namespace vvf::workbench {
    namespace {
        using ManagerCall = void (*)(void*);
        ManagerCall nativeUpdate{}, nativeDestroy{};

        bool plausible(const void* pointer)
        {
            const auto value = reinterpret_cast<std::uintptr_t>(pointer);
            return value >= 0x10000 && value < 0x800000000000 && !(value & 7);
        }
        template<class T> T field(const void* object, std::size_t offset)
        { return *reinterpret_cast<const T*>(static_cast<const std::byte*>(object) + offset); }

        struct Snapshot {
            RE::NiAVObject* root{};
            std::uint32_t form{};
            bool loading{};
        };
        bool readSnapshot(void* manager, Snapshot& out, unsigned& stage, bool loadingOnly)
        {
            __try {
                // Constructor/destructor 1413068B0/141306BC0 install this
                // manager vtable. No flat ExamineMenu struct offsets are used.
                stage = 1;
                if (!plausible(manager) || field<std::uintptr_t>(manager, 0) !=
                    REL::Module::get().base() + 0x2DC99D8) return false;
                // 1413068B0 initializes both; 141306E70 consumes the deferred
                // refresh and completes the async load before exposing the root.
                stage = 2;
                out.loading = field<void*>(manager, 0xA8) || field<std::uint8_t>(manager, 0x140);
                if (loadingOnly || out.loading) { stage = 0; return true; }
                stage = 3;
                const auto count = field<std::uint32_t>(manager, 0x40);
                if (!count) { stage = 0; return true; }
                const auto offset = activeRecordOffset(count);
                if (!offset) return false;
                stage = 4;
                const auto* records = field<const std::byte*>(manager, 0x30);
                if (!plausible(records)) return false;
                // Stride witnesses: 141306E70, 1413072B0, 141313120.
                // Record constructor 1413065A0 retains root +10 and stores
                // effective form +8; 141309560 and 1413072B0 read those slots.
                const auto* record = records + *offset;
                stage = 5;
                const auto* form = field<RE::TESForm*>(record, 8);
                if (!plausible(form)) return false;
                out.form = form->GetFormID();
                stage = 6;
                auto* root = field<RE::NiAVObject*>(record, 0x10);
                if (!root) { out.form = 0; stage = 0; return true; }
                if (!plausible(root) || !plausible(field<void*>(root, 0))) return false;
                stage = 7;
                auto* rtti = root->GetRTTI();
                for (unsigned depth = 0; rtti && depth < 16; ++depth, rtti = rtti->GetBaseRTTI()) {
                    if (!plausible(rtti) || !rtti->GetName()) return false;
                    if (std::strcmp(rtti->GetName(), "NiAVObject") == 0) {
                        out.root = root; stage = 0; return true;
                    }
                }
                return false;
            } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
        }

        // The native menu's serialized preview update/destruction callbacks own
        // this state. The game-task pump never accesses it. Manager identity is
        // numeric only; the current scene and our culled leaves have strong refs.
        class Preview {
        public:
            void clear()
            {
                _visibility.clear();
                _root.reset();
                _schedule = {};
                _manager = 0;
            }
            void destroy(void* manager)
            {
                if (_manager != reinterpret_cast<std::uintptr_t>(manager)) return;
                spdlog::info("Workbench preview released: form={:08X}; owned culls restored", _schedule.form);
                clear();
            }
            void update(void* manager, bool refreshed)
            {
                Snapshot snapshot;
                unsigned stage{};
                if (!readSnapshot(manager, snapshot, stage, false)) {
                    VVF_SAMPLE_WARN("Workbench preview unavailable: stage={} (manager/load/count/records/form/root/RTTI)", stage);
                    clear();
                    return;
                }
                const auto identity = reinterpret_cast<std::uintptr_t>(manager);
                if (_manager != identity) { clear(); _manager = identity; }
                const auto now = GetTickCount64();
                if (_schedule.observe(reinterpret_cast<std::uintptr_t>(snapshot.root), snapshot.form,
                        snapshot.loading, refreshed, now)) {
                    _visibility.clear();
                    _root.reset(snapshot.root);
                    spdlog::info("Workbench preview selected: form={:08X} root={:X}", snapshot.form,
                        reinterpret_cast<std::uintptr_t>(snapshot.root));
                }
                const auto revision = weapon_texture_alpha::revision();
                if (!_schedule.ready(now, revision)) return;
                const std::array<RE::NiAVObject*, 1> roots{_root.get()};
                const auto result = _visibility.update(roots, _schedule.form);
                _schedule.patch.finish(result.texturesPending, result.materialUnavailable, now, revision);
                if (result.changed || !_schedule.patch.active)
                    spdlog::info("Workbench preview culling: form={:08X} root={:X} changed={} texturesPending={} materialUnavailable={}",
                        _schedule.form, _schedule.root, result.changed, result.texturesPending, result.materialUnavailable);
                if (result.materialUnavailable && !_schedule.patch.active)
                    spdlog::warn("Workbench preview material remained unavailable: form={:08X}", _schedule.form);
            }
        private:
            std::uintptr_t _manager{};
            RE::NiPointer<RE::NiAVObject> _root;
            weapon_material_visibility::State _visibility;
            PreviewSchedule _schedule;
        };
        // Never destroyed: an engine object released in DLL detach raises R6025 during ExitProcess.
        Preview& preview() { static auto* value = new Preview; return *value; }

        void updateHook(void* manager) noexcept
        {
            Snapshot before;
            unsigned stage{};
            const bool valid = readSnapshot(manager, before, stage, true);
            nativeUpdate(manager);
            try { preview().update(manager, valid && before.loading); }
            catch (...) { VVF_SAMPLE_WARN("Workbench preview culling update failed"); }
        }
        void destroyHook(void* manager) noexcept
        {
            try { preview().destroy(manager); }
            catch (...) { VVF_SAMPLE_WARN("Workbench preview culling cleanup failed"); }
            nativeDestroy(manager);
        }
    }

    bool install()
    {
        // FO4VR 1.2.72: base constructor 140BF9D90 and destructor 140BF9F90
        // agree on manager +110. The update tail is inherited by ExamineMenu
        // (vtable 142D52068, slot +28) and crafting menus. Wrap only these paths,
        // preserving shared inventory/preview hooks, including Inventory3DFix.
        // The manager offset loads before the patched tail jump and call; those two
        // reach the native functions or another plugin's detour, and the hooks call
        // through whichever is there (write_call/write_branch return it).
        constexpr std::array<std::uint8_t, 7> updateBytes{ 0x48,0x81,0xC1,0x10,0x01,0x00,0x00 };
        constexpr std::array<std::uint8_t, 5> updateJump{ 0xE9,0x34,0xC7,0x70,0x00 };
        constexpr std::array<std::uint8_t, 7> destroyBytes{ 0x48,0x8D,0x8F,0x10,0x01,0x00,0x00 };
        const auto base = REL::Module::get().base();
        const auto update = RPS::Runtime::HookChain::resolveEntry(base + 0xBFA737, updateJump);
        const auto destroy = RPS::Runtime::HookChain::resolveCall(base + 0xBFA1D8, base + 0xBFA1D8 + 5 + 0x0070C9E3);
        if (std::memcmp(reinterpret_cast<const void*>(base + 0xBFA730), updateBytes.data(), updateBytes.size()) ||
            std::memcmp(reinterpret_cast<const void*>(base + 0xBFA1D1), destroyBytes.data(), destroyBytes.size()) ||
            !update || !destroy) {
            spdlog::error("Workbench culling not installed: native preview update/teardown instructions differ");
            return false;
        }
        for (const auto* resolved : { &update, &destroy }) {
            if (resolved->foreign())
                spdlog::info("Workbench culling: a preview call is already hooked by {}; VVF calls through it", resolved->owner);
        }
        auto& trampoline = F4SE::GetTrampoline();
        nativeDestroy = reinterpret_cast<ManagerCall>(trampoline.write_call<5>(base + 0xBFA1D8, destroyHook));
        nativeUpdate = reinterpret_cast<ManagerCall>(trampoline.write_branch<5>(base + 0xBFA737, updateHook));
        spdlog::info("Workbench material culling installed: native preview owner, selection/refresh tracking, teardown restoration");
        return true;
    }
}
