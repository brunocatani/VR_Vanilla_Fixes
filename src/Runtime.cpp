#include "Runtime.h"
#include "RecoilRecovery.h"
#include "LoadedCells.h"
#include "PatchSchedule.h"
#include "WeaponMaterialVisibility.h"
#include "WeaponSceneTraversal.h"
#include "WeaponTextureAlphaCache.h"
#include "WorldWeaponVisibilityEvents.h"
#include "Log.h"
#include "LooseWeaponTrace.h"
#include "ReferenceChanges.h"
#include <RE/Bethesda/Events.h>
#include <cstdio>
#include <memory>

namespace vvf {
    namespace {
        using LoadEvent = RE::TESObjectLoadedEvent;
        using LoadSink = RE::BSTEventSink<LoadEvent>;
        using ContainerEvent = RE::TESContainerChangedEvent;
        using ContainerSink = RE::BSTEventSink<ContainerEvent>;
        using Clock = std::chrono::steady_clock;
        bool isWeapon(const RE::TESObjectREFR* ref)
        {
            const auto* base = ref ? ref->GetObjectReference() : nullptr;
            return base && base->Is(RE::ENUM_FORM_ID::kWEAP);
        }
        bool readNativeWeaponRoots(RE::PlayerCharacter* player, RE::NiAVObject*& primary,
            RE::NiAVObject*& offset, unsigned& stage)
        {
            __try {
                // Constructor 140EED4F0 initializes both pointer slots. Native
                // 140EF93A0 reads +708 as a scene node; 140EF5BE0 reads +718
                // and supplies it to the first-person arm placement routine.
                const auto* bytes = reinterpret_cast<const char*>(player);
                stage = 1;
                primary = *reinterpret_cast<RE::NiAVObject* const*>(bytes + 0x708);
                offset = *reinterpret_cast<RE::NiAVObject* const*>(bytes + 0x718);
                RE::NiAVObject* roots[]{ primary, offset };
                for (auto* root : roots) {
                    ++stage;
                    if (!root) continue;
                    const auto p = reinterpret_cast<std::uintptr_t>(root);
                    if (p < 0x10000 || p >= 0x800000000000 || (p & 7) || !root->IsNode()) return false;
                }
                stage = 0;
                return true;
            } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
        }

        // The equipped list is not ordered by hand: each entry carries its own index, and a second weapon
        // left alone can be the list's only entry while still holding index 1.
        template <class Process>
        const RE::EquippedItem* equippedAt(Process* process, std::uint32_t index)
        {
            if (!process || process->equippedItems.size() > 32) return nullptr;
            for (const auto& entry : process->equippedItems) {
                if (entry.equipIndex.index == index) return std::addressof(entry);
            }
            return nullptr;
        }
        std::uint32_t weaponForm(const RE::EquippedItem* item)
        {
            const auto* base = item ? item->item.object : nullptr;
            return base && base->Is(RE::ENUM_FORM_ID::kWEAP) ? base->GetFormID() : 0;
        }

        // Identity of the roots and their immediate children, to spot a changed composition cheaply.
        std::uint64_t sceneKey(std::uint64_t key, std::span<RE::NiAVObject* const> roots)
        {
            for (auto* root : roots) {
                key = (key ^ reinterpret_cast<std::uintptr_t>(root)) * 1099511628211ull;
                if (auto* node = root ? root->IsNode() : nullptr) {
                    const auto end = (std::min)(std::size_t{32}, static_cast<std::size_t>(node->children.capacity()));
                    for (std::size_t i = 0; i < end; ++i) key = (key ^ reinterpret_cast<std::uintptr_t>(node->children[static_cast<std::uint16_t>(i)].get())) * 1099511628211ull;
                }
            }
            return key;
        }

        class Runtime final : public LoadSink, public ContainerSink, public RE::BSTEventSink<RE::MenuOpenCloseEvent>
        {
        public:
            void install(const Settings& settings)
            {
                _settings = settings;
                if (_settings.weaponMaterialVisibility) {
                    // 14041EE80/14041EEB0 obtain 14042B8D0 then register/unregister.
                    REL::Relocation<void (*)(LoadSink*)>{ REL::Offset(0x41EE80) }(this);
                    // Container registration/unregistration 14041D8E0/14041D910
                    // share source 14042ABB0. Drops bypass object-load events when
                    // reusing an inventory reference, but 1403E2770 always sends
                    // the dropped reference through SendContainerChangedEvent.
                    REL::Relocation<void (*)(ContainerSink*)>{ REL::Offset(0x41D8E0) }(this);
                    weapon_texture_alpha::start();
                    _prepareScenes.store(true, std::memory_order_release);
                    spdlog::info("Object-load and inventory-transition tracking installed; startup catch-up and event-driven material patching enabled");
                    spdlog::info("Material culling revision=2: native visibility setter with parent geometry invalidation");
                    spdlog::info("Loose visibility diagnostics: revision=1 enabled={} referenceLimit={} observationsMs=0,1000,10000", loose_weapon_trace::enabled, loose_weapon_trace::referenceLimit);
                }
                // Both features avoid live engine data while a save is loading.
                if (auto* ui = RE::UI::GetSingleton()) ui->RegisterSink<RE::MenuOpenCloseEvent>(this);
                _installed = true;
                if (_settings.recoilRecovery)
                    spdlog::info("Recoil recovery: equipped-player zero springs corrected to 150; nonzero values preserved");
            }
            void reset()
            {
                _acceptScenes.store(false, std::memory_order_release);
                _active = false;
                for (std::size_t i = 0; i < _count; ++i) _slots[i].clear();
                _equipped.clear();
                _equippedSchedule = {};
                _secondEquipped.clear();
                _secondSchedule = {};
                _secondModel.reset();
                _secondKey = _secondLookupAt = 0;
                _secondInstance = 0;
                _secondForm = 0;
                _weapon.reset();
                _firstPerson.reset();
                _equippedKey = 0;
                _equippedForm = 0;
                _equippedInstance = 0;
                _cells = {};
                _count = _cursor = _jobs = 0;
                _auditSlots = _auditCursor = _tracedReferences = 0;
                _pending.discard();
                _containerChanges.discard();
                _referenceChanges.drain([](std::uint32_t) {});
                _frames = 0;
                _scans = _changed = _admitted = _events = _startupReferences = 0;
                _containerEvents = _worldDrops = 0;
            }
            void begin()
            {
                if (!_installed) return;
                _active = true;
                _acceptScenes.store(_settings.weaponMaterialVisibility, std::memory_order_release);
                _startup = _settings.weaponMaterialVisibility;
                _dirty.store(true, std::memory_order_release);
                if (_startup) spdlog::info("New session: startup weapon patch scheduled");
            }
            void update()
            {
                if (!_installed || !_active || _loading.load(std::memory_order_acquire)) return;
                auto* player = RE::PlayerCharacter::GetSingleton();
                if (!player || !player->Get3D() || !player->GetParentCell()) return;
                if (_settings.recoilRecovery) recoil_recovery::repairEquippedWeapon(player);
                if (!_settings.weaponMaterialVisibility) return;
                const auto now = GetTickCount64();
                const auto revision = weapon_texture_alpha::revision();
                if (_startup) { _cells.capture(); _startup = false; }
                if (_overflow.exchange(false, std::memory_order_acq_rel)) {
                    // Lost events require one bounded reconciliation, never a
                    // permanent polling path. Normally this branch stays idle.
                    spdlog::warn("Weapon event queue overflow: scheduling one loaded-cell reconciliation");
                    _cells.capture();
                }
                world_weapon_material_visibility::ObjectLoadEvent event;
                for (unsigned n = 0; n < 256 && _pending.pop(event); ++n) {
                    ++_events;
                    if (!event.loaded) { remove(event.referenceID, "object-unloaded"); continue; }
                    if (event.referenceID == 0x14) _dirty.store(true, std::memory_order_release);
                    auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(event.referenceID);
                    admit(ref, now, "object-loaded");
                }
                world_weapon_material_visibility::ContainerChangeEvent change;
                for (unsigned n = 0; n < 64 && _containerChanges.pop(change); ++n) {
                    ++_containerEvents;
                    const auto* base = RE::TESForm::GetFormByID(change.baseObjectID);
                    if (!base || !base->Is(RE::ENUM_FORM_ID::kWEAP)) continue;
                    if (change.oldContainerID == 0x14 || change.newContainerID == 0x14)
                        _dirty.store(true, std::memory_order_release);
                    if (!world_weapon_material_visibility::entersWorld(change)) continue;
                    ++_worldDrops;
                    auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(change.referenceID);
                    spdlog::info("Weapon inventory-to-world transition: ref={:08X} weapon={:08X} oldContainer={:08X} count={} resolved={} root={:X}",
                        change.referenceID, change.baseObjectID, change.oldContainerID, change.count,
                        ref != nullptr, reinterpret_cast<std::uintptr_t>(ref ? ref->Get3D() : nullptr));
                    // Requeue even a previously settled reference: a drop can
                    // reuse its form ID while replacing/resetting the world 3D.
                    // Missing 3D waits in the existing bounded patch job.
                    admit(ref, now, "inventory-drop", true);
                }
                // Explicit restoration wins over older queued unload notices.
                // Resolve the current state, never the consumer's old pointer.
                _referenceChanges.drain([&](std::uint32_t id) {
                    auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id);
                    if (!isWeapon(ref)) return;
                    spdlog::info("Consumer weapon model transition: ref={:08X} weapon={:08X} disabled={} root={:X}",
                        id, ref->GetObjectReference()->GetFormID(), ref->IsDisabled(),
                        reinterpret_cast<std::uintptr_t>(ref->Get3D()));
                    admit(ref, now, "consumer-model", true);
                });
                if (_cells.active) {
                    std::array<RE::NiPointer<RE::TESObjectREFR>, 256> batch;
                    std::size_t written = 0;
                    _cells.next(batch, written);
                    _startupReferences += written;
                    for (std::size_t i = 0; i < written; ++i) admit(batch[i].get(), now, "startup");
                    if (!_cells.active) spdlog::info("Startup discovery complete: references={} weapons={}", _startupReferences, _count);
                }
                updateEquipped(player, now, revision);
                // The fixed registry is weak ownership plus owned cull leaves.
                // Settled entries are skipped without touching their scene.
                unsigned processed = 0;
                const auto deadline = Clock::now() + std::chrono::milliseconds(1);
                for (std::size_t visited = 0; _jobs && visited < _count && processed < 4; ++visited) {
                    _cursor %= _count;
                    auto& slot = _slots[_cursor++];
                    if (!slot.schedule.ready(now, revision)) continue;
                    ++processed;
                    const auto ref = slot.handle.get();
                    if (!ref || ref->IsDeleted() || ref->IsDisabled() || !isWeapon(ref.get())) {
                        remove(slot.id, "reference-expired-disabled-or-deleted"); continue;
                    }
                    const RE::NiPointer<RE::NiAVObject> root{ ref->Get3D() };
                    if (!root) {
                        slot.schedule.finish(false, true, now, revision);
                        if (!slot.schedule.active) {
                            --_jobs;
                            spdlog::warn("Weapon model never became ready: reference={:08X}", slot.id);
                        }
                        continue;
                    }
                    if (!slot.visibility) slot.visibility = std::make_unique<weapon_material_visibility::State>();
                    const std::array<RE::NiAVObject*, 1> roots{ root.get() };
                    const auto result = slot.visibility->update(roots, ref->GetObjectReference()->GetFormID());
                    ++_scans;
                    if (result.changed) {
                        ++_changed;
                        spdlog::info("Loose weapon cull applied: reference={:08X} weapon={:08X}", slot.id, ref->GetObjectReference()->GetFormID());
                    }
                    slot.schedule.finish(result.texturesPending, result.materialUnavailable, now, revision);
                    if (!slot.schedule.active) --_jobs;
                    if constexpr (loose_weapon_trace::enabled) {
                        if (slot.trace.sampled) {
                            slot.trace.lastPatchedRoot = reinterpret_cast<std::uintptr_t>(root.get());
                            ++slot.trace.patchPasses;
                            if (slot.trace.patchPasses <= 4 || (!slot.schedule.active && !slot.trace.schedule.started)) {
                                spdlog::info("Loose visibility patch pass: ref={:08X} weapon={:08X} pass={} root={:X} changed={} texturesPending={} materialUnavailable={} jobActive={} textureRevision={}",
                                    slot.id, ref->GetObjectReference()->GetFormID(), slot.trace.patchPasses,
                                    slot.trace.lastPatchedRoot, result.changed, result.texturesPending, result.materialUnavailable, slot.schedule.active, revision);
                            }
                            if (!slot.schedule.active && !slot.trace.schedule.started) {
                                slot.trace.schedule.arm(now);
                                ++_auditSlots;
                            }
                        }
                    }
                    if (Clock::now() >= deadline) break;
                }
                if constexpr (loose_weapon_trace::enabled) traceLooseModels(now);
                if (_frames < 601) ++_frames;
                if (_frames == 1 || _frames == 120 || _frames == 600) {
                    spdlog::info("Material runtime: frame={} loadEvents={} containerEvents={} drops={} startupRefs={} admitted={} tracked={} scenePasses={} patched={}",
                        _frames, _events, _containerEvents, _worldDrops, _startupReferences, _admitted, _count, _scans, _changed);
                }
            }

            bool acceptsScenes() const noexcept { return _prepareScenes.load(std::memory_order_acquire); }
            void referenceChanged(std::uint32_t reference) noexcept
            {
                if (_acceptScenes.load(std::memory_order_acquire) && !_referenceChanges.push(reference))
                    _overflow.store(true, std::memory_order_release);
            }

        private:
            RE::BSEventNotifyControl ProcessEvent(const LoadEvent& event, RE::BSTEventSource<LoadEvent>*) override
            {
                // Publisher 14041EEE0 copies form ID at +0 and loaded at +4.
                // 1403EDE29 (3D assignment) and 1403F5622/5639 (cell movement)
                // publish dynamic references too. 140448C40 serializes callbacks.
                if (!_pending.push({ event.formID, event.loaded })) _overflow.store(true, std::memory_order_release);
                return RE::BSEventNotifyControl::kContinue;
            }
            RE::BSEventNotifyControl ProcessEvent(const ContainerEvent& event, RE::BSTEventSource<ContainerEvent>*) override
            {
                // 14041D940 writes old/new/base/count/ref/unique at +0/+4/+8/
                // +C/+10/+14. 1403E3C60 preserves those arguments, and the drop
                // sender 1403E2770 supplies newContainer=null and the dropped
                // form ID. 140444D40 holds its source lock around callbacks.
                // No reference lookup, graph mutation, or logging on this thread.
                if (!_containerChanges.push({ event.referenceFormID, event.baseObjectFormID,
                    event.oldContainerFormID, event.newContainerFormID, event.itemCount }))
                    _overflow.store(true, std::memory_order_release);
                return RE::BSEventNotifyControl::kContinue;
            }
            RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
            {
                const std::string_view name{ event.menuName.c_str() ? event.menuName.c_str() : "" };
                if (name == "LoadingMenu") _loading.store(event.opening, std::memory_order_release);
                if (!event.opening && (name == "ExamineMenu" || name == "LoadingMenu")) _dirty.store(true, std::memory_order_release);
                return RE::BSEventNotifyControl::kContinue;
            }
            void admit(RE::TESObjectREFR* ref, std::uint64_t now, const char* source, bool modelTransition = false)
            {
                if (!isWeapon(ref) || ref->IsDeleted() || ref->IsDisabled()) return;
                const auto handle = ref->GetHandle();
                if (!handle) return;
                std::size_t i = 0;
                while (i < _count && _slots[i].id != ref->GetFormID()) ++i;
                if (i == _slots.size()) { VVF_SAMPLE_WARN("World weapon registry full: {}", _count); return; }
                if (i == _count) { ++_count; ++_admitted; }
                auto& slot = _slots[i];
                if (slot.handle != handle) {
                    if (slot.schedule.active) --_jobs;
                    if constexpr (loose_weapon_trace::enabled) {
                        if (slot.trace.schedule.pending()) --_auditSlots;
                    }
                    slot.clear();
                }
                slot.id = ref->GetFormID();
                slot.handle = handle;
                if constexpr (loose_weapon_trace::enabled) {
                    if (modelTransition && _tracedReferences < loose_weapon_trace::referenceLimit) {
                        if (slot.trace.schedule.pending()) --_auditSlots;
                        slot.trace = {};
                    }
                    if (!slot.trace.sampled && _tracedReferences < loose_weapon_trace::referenceLimit) {
                        slot.trace.sampled = true;
                        ++_tracedReferences;
                        spdlog::info("Loose visibility admission: ref={:08X} weapon={:08X} source={} root={:X}",
                            slot.id, ref->GetObjectReference()->GetFormID(), source, reinterpret_cast<std::uintptr_t>(ref->Get3D()));
                    }
                }
                if (!slot.schedule.active) ++_jobs;
                slot.schedule.request(now);
            }
            void remove(std::uint32_t id, const char* reason)
            {
                for (std::size_t i = 0; i < _count; ++i) {
                    if (_slots[i].id != id) continue;
                    if (_slots[i].schedule.active) --_jobs;
                    if constexpr (loose_weapon_trace::enabled) {
                        auto& slot = _slots[i];
                        if (slot.trace.schedule.pending()) --_auditSlots;
                        if (slot.trace.sampled) {
                            spdlog::info("Loose visibility release: ref={:08X} reason={} lastPatchedRoot={:X} patchPasses={} observations={} restoringOwnedCulls=true",
                                id, reason, slot.trace.lastPatchedRoot, slot.trace.patchPasses, slot.trace.schedule.next);
                            const auto ref = slot.handle.get();
                            const RE::NiPointer<RE::NiAVObject> root{ ref ? ref->Get3D() : nullptr };
                            if (slot.visibility) slot.visibility->traceLoose(root.get(), id, 3, false);
                        }
                    }
                    _slots[i].clear();
                    --_count;
                    if (i != _count) _slots[i] = std::move(_slots[_count]);
                    _slots[_count] = {};
                    return;
                }
            }
            void traceLooseModels(std::uint64_t now)
            {
                if (!_auditSlots || !_count) return;
                for (std::size_t visited = 0; visited < _count; ++visited) {
                    _auditCursor %= _count;
                    auto& slot = _slots[_auditCursor++];
                    auto& trace = slot.trace;
                    if (!trace.schedule.due(now)) continue;
                    const auto observation = static_cast<unsigned>(trace.schedule.next);
                    trace.schedule.advance();
                    if (!trace.schedule.pending()) --_auditSlots;
                    const auto ref = slot.handle.get();
                    const RE::NiPointer<RE::NiAVObject> root{ ref ? ref->Get3D() : nullptr };
                    const auto currentRoot = reinterpret_cast<std::uintptr_t>(root.get());
                    const bool replaced = currentRoot != trace.lastPatchedRoot;
                    spdlog::info("Loose visibility observation: ref={:08X} observation={} elapsedMs={} referenceAlive={} lastPatchedRoot={:X} currentRoot={:X} rootReplaced={} rootName='{}' rootCulled={} rootPosition=({:.2f},{:.2f},{:.2f}) patchActive={}",
                        slot.id, observation, now - trace.schedule.settledAt, ref != nullptr,
                        trace.lastPatchedRoot, currentRoot, replaced, root ? root->name.c_str() : "<none>",
                        root && root->GetAppCulled(), root ? root->world.translate.x : 0.0f,
                        root ? root->world.translate.y : 0.0f, root ? root->world.translate.z : 0.0f, slot.schedule.active);
                    if (slot.visibility) slot.visibility->traceLoose(root.get(), slot.id, observation, observation == 0 || replaced);
                    return; // At most one model audit per update, then stop after observation 2.
                }
            }
            void updateEquipped(RE::PlayerCharacter* player, std::uint64_t now, std::uint64_t revision)
            {
                auto* process = player->currentProcess ? player->currentProcess->middleHigh : nullptr;
                const auto* item = equippedAt(process, 0);
                const auto form = weaponForm(item);
                const auto instance = form ? reinterpret_cast<std::uintptr_t>(item->item.instanceData.get()) : 0;
                const bool dirty = _dirty.exchange(false, std::memory_order_acq_rel);
                const bool sceneChanged = _firstPerson.get() != player->firstPerson3D.get();
                if (sceneChanged) _firstPerson = player->firstPerson3D;
                {
                    const auto* second = equippedAt(process, 1);
                    const auto secondForm = weaponForm(second);
                    const auto secondInstance = secondForm ? reinterpret_cast<std::uintptr_t>(second->item.instanceData.get()) : 0;
                    updateSecondEquipped(secondForm, secondInstance, dirty || sceneChanged, now, revision);
                }
                if (dirty || sceneChanged || form != _equippedForm || instance != _equippedInstance) {
                    _weapon.reset();
                    // One bounded name lookup when the equipped graph changes.
                    weapon_scene::visitScene(_firstPerson.get(), [&](RE::NiAVObject* node) {
                        if (node->name == "Weapon") { _weapon.reset(node); return false; }
                        return true;
                    });
                    _equippedForm = form;
                    _equippedInstance = instance;
                    _equippedSchedule.request(now);
                }
                // Retain the exact native roots used by the proven equipped
                // fix (ROCK Fo4VrRuntime PlayerNodes: +708/+718). Only these
                // roots and their immediate child identities are checked here;
                // material/geometry traversal is scheduled on composition change.
                std::array<RE::NiAVObject*, 3> roots{ _weapon.get() };
                unsigned stage = 0;
                if (!readNativeWeaponRoots(player, roots[1], roots[2], stage)) {
                    VVF_SAMPLE_WARN("Equipped weapon roots unavailable: stage={}", stage);
                    return;
                }
                const auto key = sceneKey(form, roots);
                if (key != _equippedKey) { _equippedKey = key; _equippedSchedule.request(now); }
                if (!form) {
                    _equipped.clear();
                    _equippedSchedule = {};
                    return;
                }
                if (!_equippedSchedule.ready(now, revision)) return;
                const auto result = _equipped.update(roots, form);
                ++_scans;
                _equippedSchedule.finish(result.texturesPending, result.materialUnavailable, now, revision);
                if (result.changed) {
                    ++_changed;
                    spdlog::info("Equipped weapon patched: weapon={:08X}", form);
                    // Versioned event contract: 0x56564601, no payload, game
                    // thread. Optional collision consumers refresh their cache.
                    F4SE::GetMessagingInterface()->Dispatch(0x56564601, nullptr, 0, nullptr);
                }
            }
            // A second weapon, held through equipped index 1, has its own model named "Weapon  (<form>)" under
            // the first-person WeaponLeft node, outside the primary roots. It gets the same material rule on its
            // own schedule. Retiring a model detaches it, so a detached one is looked up again.
            void updateSecondEquipped(std::uint32_t form, std::uintptr_t instance, bool refresh, std::uint64_t now, std::uint64_t revision)
            {
                if (refresh || form != _secondForm || instance != _secondInstance || (_secondModel && !_secondModel->parent)) {
                    _secondModel.reset();
                    _secondLookupAt = 0;
                    _secondForm = form;
                    _secondInstance = instance;
                    _secondSchedule.request(now);
                }
                if (!form) {
                    _secondEquipped.clear();
                    _secondSchedule = {};
                    return;
                }
                // A bounded name lookup, retried until the model exists: it is built a moment after the equip,
                // and its invisible parts show until this finds it.
                if (!_secondModel && now >= _secondLookupAt) {
                    _secondLookupAt = now + 100;
                    char name[32]{};
                    std::snprintf(name, sizeof(name), "Weapon  (%08X)", form);
                    const auto search = weapon_scene::visitScene(_firstPerson.get(), [&](RE::NiAVObject* node) {
                        if (node->name == name && node->parent && node->parent->name == "WeaponLeft") { _secondModel.reset(node); return false; }
                        return true;
                    });
                    if (!_secondModel && (search.truncated || now >= _secondSchedule.deadline)) VVF_SAMPLE_WARN("Second equipped weapon model not found: form={:08X} visited={} truncated={}", form, search.visited, search.truncated);
                }
                if (!_secondModel) return;
                const std::array<RE::NiAVObject*, 1> roots{ _secondModel.get() };
                const auto key = sceneKey(form, roots);
                if (key != _secondKey) { _secondKey = key; _secondSchedule.request(now); }
                if (!_secondSchedule.ready(now, revision)) return;
                const auto result = _secondEquipped.update(roots, form);
                ++_scans;
                _secondSchedule.finish(result.texturesPending, result.materialUnavailable, now, revision);
                if (result.changed) {
                    ++_changed;
                    spdlog::info("Second equipped weapon patched: weapon={:08X}", form);
                    F4SE::GetMessagingInterface()->Dispatch(0x56564601, nullptr, 0, nullptr);
                }
            }
            struct Slot {
                std::uint32_t id = 0;
                RE::ObjectRefHandle handle;
                std::unique_ptr<weapon_material_visibility::State> visibility;
                PatchSchedule schedule;
                struct Trace {
                    bool sampled = false;
                    unsigned patchPasses = 0;
                    std::uintptr_t lastPatchedRoot = 0;
                    loose_weapon_trace::Schedule schedule;
                } trace;
                void clear() { if (visibility) visibility->clear(); *this = {}; }
            };
            world_weapon_material_visibility::PendingObjectLoads _pending;
            world_weapon_material_visibility::PendingContainerChanges _containerChanges;
            ReferenceChanges _referenceChanges;
            std::atomic<bool> _acceptScenes{false};
            std::atomic<bool> _prepareScenes{false};
            std::atomic<bool> _overflow{false}, _loading{false}, _dirty{true};
            std::array<Slot, 1024> _slots{};
            std::size_t _count = 0, _cursor = 0, _jobs = 0;
            std::size_t _auditSlots = 0, _auditCursor = 0, _tracedReferences = 0;
            LoadedCells _cells;
            weapon_material_visibility::State _equipped;
            PatchSchedule _equippedSchedule;
            weapon_material_visibility::State _secondEquipped;
            PatchSchedule _secondSchedule;
            RE::NiPointer<RE::NiAVObject> _secondModel;
            std::uint64_t _secondKey = 0, _secondLookupAt = 0;
            std::uintptr_t _secondInstance = 0;
            std::uint32_t _secondForm = 0;
            RE::NiPointer<RE::NiAVObject> _firstPerson, _weapon;
            std::uint64_t _equippedKey = 0, _scans = 0, _changed = 0, _admitted = 0, _events = 0, _startupReferences = 0;
            std::uint64_t _containerEvents = 0, _worldDrops = 0;
            std::uintptr_t _equippedInstance = 0;
            std::uint32_t _equippedForm = 0;
            unsigned _frames = 0;
            bool _installed = false, _active = false, _startup = false;
            Settings _settings;
        };
        // Lives until the process ends and is never destroyed. It holds engine references and event
        // registrations, and static destruction runs in DLL detach, after the engine has shut down:
        // releasing them there called into torn-down engine objects and raised R6025 during
        // ExitProcess, where the box cannot be killed. Sessions end through endSession().
        Runtime& runtime() { static auto* value = new Runtime; return *value; }
    }
    bool install(const Settings& settings)
    {
        if (!RE::UI::GetSingleton()) return false;
        runtime().install(settings);
        return true;
    }
    void beginSession() { runtime().begin(); }
    void endSession() { runtime().reset(); }
    bool acceptsWeaponScenes() noexcept { return runtime().acceptsScenes(); }
    api::SceneResult prepareWeaponDisplay(void* root) noexcept
    {
        if (!acceptsWeaponScenes()) return {api::SceneStatus::Disabled};
        try {
            return weapon_material_visibility::prepareDisplay(static_cast<RE::NiAVObject*>(root));
        } catch (...) {
            VVF_SAMPLE_WARN("Consumer weapon display preparation failed");
            return {};
        }
    }
    void referenceChanged(std::uint32_t reference) noexcept { runtime().referenceChanged(reference); }
    void update() noexcept
    {
        try { runtime().update(); }
        catch (const std::exception& e) { VVF_SAMPLE_WARN("Material update failed: {}", e.what()); }
        catch (...) { VVF_SAMPLE_WARN("Material update failed"); }
    }
}
