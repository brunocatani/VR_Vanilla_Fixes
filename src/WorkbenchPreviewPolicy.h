#pragma once
#include "PatchSchedule.h"
#include <cstddef>
#include <cstdint>
#include <optional>

namespace vvf::workbench {
    // Native manager constructor 1413068B0 reserves seven 0xA0 records;
    // 141309560 evicts the oldest at seven. 141306E70 renders the last one.
    constexpr std::optional<std::size_t> activeRecordOffset(std::uint32_t count)
    {
        if (!count || count > 7) return std::nullopt;
        return (count - 1) * std::size_t{0xA0};
    }

    struct PreviewSchedule {
        std::uintptr_t root{};
        std::uint32_t form{};
        bool loading{};
        PatchSchedule patch;

        // True means the caller must retire its old owned culls/root. A native
        // refresh can change materials without changing the model address.
        bool observe(std::uintptr_t nextRoot, std::uint32_t nextForm,
            bool pendingLoad, bool nativeRefresh, std::uint64_t now)
        {
            loading = pendingLoad;
            if (loading) return false;
            const bool changed = root != nextRoot || form != nextForm;
            root = nextRoot;
            form = nextForm;
            if (!root) patch = {};
            else if (changed || nativeRefresh) patch.request(now);
            return changed;
        }
        bool ready(std::uint64_t now, std::uint64_t revision) const
        { return root && !loading && patch.ready(now, revision); }
    };
}
