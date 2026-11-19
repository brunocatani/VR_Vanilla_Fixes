#include "LeveledListSearch.h"
#include <array>
#include <cstring>
#include <mutex>
#include <unordered_set>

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

        // Temporary call-pattern trace: how many lookups, how many distinct (list, form) questions, lists visited and
        // time spent, reported per load phase. Guarded by one mutex; removed once the pattern is measured.
        struct Trace
        {
            std::mutex                                                   lock;
            std::uint64_t                                                calls = 0, found = 0, visits = 0;
            std::int64_t                                                 ticks = 0;
            std::unordered_set<std::uint64_t>                            pairs, roots, targets;
        };
        Trace&                     trace() { static Trace t; return t; }
        thread_local std::uint64_t traceVisits = 0;
        struct TracedLists : EngineLists
        {
            static std::size_t count(const Node* list) noexcept { ++traceVisits; return EngineLists::count(list); }
        };

        // Called by the engine on whichever thread searches (its data load and its save load use different worker
        // threads), never re-entered: the search calls no engine code. Each thread keeps its own scratch, so there is
        // no shared state and no lock.
        bool containsForm(const RE::TESLeveledList* list, std::uint32_t formID) noexcept
        {
            thread_local Scratch scratch;
            LARGE_INTEGER        t0, t1;
            QueryPerformanceCounter(&t0);
            traceVisits = 0;
            const bool result = contains<TracedLists>(list, formID, scratch);
            QueryPerformanceCounter(&t1);
            auto&            t = trace();
            std::scoped_lock guard(t.lock);
            ++t.calls;
            t.found += result;
            t.visits += traceVisits;
            t.ticks += t1.QuadPart - t0.QuadPart;
            const auto root = reinterpret_cast<std::uintptr_t>(list);
            t.pairs.insert(root * 0x9E3779B97F4A7C15ull ^ formID);
            t.roots.insert(root);
            t.targets.insert(formID);
            return result;
        }

        constexpr std::uintptr_t kSearchRva = 0x340360;
        // mov [rsp+10h],edx; push rbx; push rbp; push rdi; sub rsp,20h; xor ebp,ebp; then the first byte of lea
        constexpr std::array<std::uint8_t, 14> kSearchPrologue{ 0x89, 0x54, 0x24, 0x10, 0x53, 0x55, 0x57,
                                                                0x48, 0x83, 0xEC, 0x20, 0x33, 0xED, 0x48 };
    }

    void reportTrace(const char* phase)
    {
        auto&            t = trace();
        std::scoped_lock guard(t.lock);
        LARGE_INTEGER    frequency;
        QueryPerformanceFrequency(&frequency);
        spdlog::info("Leveled search trace [{}]: {} lookups ({} found), {} distinct (list, form), {} lists, {} forms, "
                     "{} lists visited, {:.2f} s",
            phase, t.calls, t.found, t.pairs.size(), t.roots.size(), t.targets.size(), t.visits,
            static_cast<double>(t.ticks) / static_cast<double>(frequency.QuadPart));
        t.calls = t.found = t.visits = 0;
        t.ticks = 0;
        t.pairs.clear();
        t.roots.clear();
        t.targets.clear();
    }

    bool install()
    {
        const auto target = REL::Module::get().base() + kSearchRva;
        if (std::memcmp(reinterpret_cast<const void*>(target), kSearchPrologue.data(), kSearchPrologue.size()) != 0) {
            spdlog::error("Leveled list search at {:X} has unexpected code (patched by another plugin?); not replaced", target);
            return false;
        }
        // jmp [rip+0] to the replacement: the whole function is replaced, so its first 14 bytes can be overwritten.
        std::array<std::uint8_t, 14> jump{ 0xFF, 0x25, 0, 0, 0, 0 };
        const auto destination = reinterpret_cast<std::uintptr_t>(&containsForm);
        std::memcpy(jump.data() + 6, &destination, sizeof(destination));
        REL::safe_write(target, jump.data(), jump.size());
        spdlog::info("Leveled list search replaced: each nested list is searched once per lookup");
        return true;
    }
}
