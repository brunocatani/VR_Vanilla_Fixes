#pragma once
#include <array>
#include <atomic>
#include <cstdint>

namespace vvf {
    // Multiple consumer-owner threads may publish; the game thread drains.
    // Slots contain only copied IDs. Duplicate notices coalesce; a full queue
    // requests the existing bounded loaded-cell reconciliation.
    class ReferenceChanges {
    public:
        bool push(std::uint32_t id) noexcept
        {
            if (!id) return true;
            for (std::size_t n = 0; n < _ids.size(); ++n) {
                auto& slot = _ids[(id + n) % _ids.size()];
                auto value = slot.load(std::memory_order_relaxed);
                if ((!value || value == id) && slot.compare_exchange_strong(value, id, std::memory_order_release)) return true;
            }
            return false;
        }
        template<class Visitor> void drain(Visitor&& visit)
        {
            for (auto& slot : _ids)
                if (const auto id = slot.exchange(0, std::memory_order_acquire)) visit(id);
        }
    private:
        std::array<std::atomic<std::uint32_t>, 256> _ids{};
    };
}
