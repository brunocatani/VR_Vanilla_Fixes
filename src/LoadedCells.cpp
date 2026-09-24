#include "LoadedCells.h"
#include "Log.h"
#include <mutex>

namespace vvf {
    namespace {
        bool plausible(const void* p)
        {
            const auto v = reinterpret_cast<std::uintptr_t>(p);
            return v >= 0x10000 && v < 0x800000000000 && (v & 7) == 0;
        }
        bool captureImpl(LoadedCells& out, unsigned& stage)
        {
            __try {
                // VR: world +60/+68 cell arrays are visited at 140D8FB20;
                // +68 allocation/count at 1400FCDF0, traversal at 1403A4E60.
                // +58 interior and +D8 worldspace: 1400FB3B0/1400F5DE0.
                // Worldspace +70 persistent cell: 14047EB40/14047EB50.
                stage = 1;
                const auto* world = *REL::Relocation<const char**>{ REL::Offset(0x5B042C0) };
                if (!plausible(world)) return false;
                stage = 2;
                const auto add = [&](RE::TESObjectCELL* cell) {
                    if (!cell) return true;
                    if (!plausible(cell) || !cell->Is(RE::ENUM_FORM_ID::kCELL)) return false;
                    const auto id = cell->GetFormID();
                    for (std::size_t i = 0; i < out.count; ++i) if (out.ids[i] == id) return true;
                    if (out.count == out.ids.size()) return false;
                    out.ids[out.count++] = id;
                    return true;
                };
                if (!add(*reinterpret_cast<RE::TESObjectCELL* const*>(world + 0x58))) return false;
                stage = 3;
                const auto* space = *reinterpret_cast<const char* const*>(world + 0xD8);
                if (space && (!plausible(space) || !add(*reinterpret_cast<RE::TESObjectCELL* const*>(space + 0x70)))) return false;
                stage = 4;
                const std::uint32_t sizes[2]{
                    *REL::Relocation<std::uint32_t*>{ REL::Offset(0x36FA898) },
                    *REL::Relocation<std::uint32_t*>{ REL::Offset(0x36FA8B0) }
                };
                for (unsigned n = 0; n < 2; ++n) {
                    if (sizes[n] > out.ids.size()) return false;
                    auto* cells = *reinterpret_cast<RE::TESObjectCELL* const* const*>(world + 0x60 + n * 8);
                    if (sizes[n] && !plausible(cells)) return false;
                    for (std::size_t i = 0; i < sizes[n]; ++i) if (!add(cells[i])) return false;
                }
                stage = 0;
                return true;
            } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
        }
    }

    bool LoadedCells::capture()
    {
        *this = {};
        unsigned stage = 0;
        if (!captureImpl(*this, stage)) {
            spdlog::warn("Startup weapon discovery incomplete: stage={} cells={}", stage, count);
        }
        active = count != 0;
        spdlog::info("Startup weapon discovery: cells={}", count);
        return active;
    }

    bool LoadedCells::next(std::array<RE::NiPointer<RE::TESObjectREFR>, 256>& output, std::size_t& written)
    {
        written = 0;
        if (!active) return false;
        if (cursor == count) { active = false; return false; }
        auto* cell = RE::TESForm::GetFormByID<RE::TESObjectCELL>(ids[cursor]);
        if (!cell) { ++cursor; referenceCursor = 0; return true; }
        // VR cell +70 pointer/+80 count and lock +C0: constructor 1403933C0,
        // walkers 1403981C0/1403A4E60; insertion 1403C7BA0 takes the same lock.
        static_assert(offsetof(RE::TESObjectCELL, references) == 0x70);
        static_assert(offsetof(RE::TESObjectCELL, spinLock) == 0xC0);
        // The header's try_lock REL ID has no VR mapping. Native 1407D6230
        // matches owner +0/count +4 in 1403A4E60 and never waits.
        static REL::Relocation<bool (*)(RE::BSSpinLock*)> tryLock{ REL::Offset(0x7D6230) };
        if (!tryLock(&cell->spinLock)) return true;
        const std::unique_lock lock(cell->spinLock, std::adopt_lock);
        const auto size = cell->references.size();
        if (size > 100000 || (size && !cell->references.data())) {
            spdlog::warn("Startup weapon discovery rejected cell {:08X}: references={}", ids[cursor], size);
            ++cursor; referenceCursor = 0;
            return true;
        }
        // Retain only this batch; no cell, array or reference pointer crosses frames.
        while (referenceCursor < size && written < output.size()) output[written++] = cell->references[static_cast<std::uint32_t>(referenceCursor++)];
        if (referenceCursor >= size) { ++cursor; referenceCursor = 0; }
        return true;
    }
}
