#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace vvf::world_weapon_material_visibility
{
    struct ObjectLoadEvent
    {
        std::uint32_t referenceID = 0;
        bool loaded = false;
    };

    struct ContainerChangeEvent
    {
        std::uint32_t referenceID = 0;
        std::uint32_t baseObjectID = 0;
        std::uint32_t oldContainerID = 0;
        std::uint32_t newContainerID = 0;
        std::int32_t count = 0;
    };

    constexpr bool entersWorld(const ContainerChangeEvent& event)
    {
        return event.referenceID != 0 && event.count > 0 &&
            event.oldContainerID != 0 && event.newContainerID == 0;
    }

    // Each engine event source serializes its own callbacks. Separate queues
    // keep those independent producers separate; only the game thread consumes
    // copied event values and touches references or scene graphs.
    template <class Event, std::size_t Capacity>
    class PendingEvents
    {
    public:
        static constexpr std::size_t kCapacity = Capacity;

        bool push(Event event) noexcept
        {
            const auto write = _write.load(std::memory_order_relaxed);
            const auto next = (write + 1) % kCapacity;
            if (next == _read.load(std::memory_order_acquire)) return false;
            _events[write] = event;
            _write.store(next, std::memory_order_release);
            return true;
        }

        bool pop(Event& event) noexcept
        {
            const auto read = _read.load(std::memory_order_relaxed);
            if (read == _write.load(std::memory_order_acquire)) return false;
            event = _events[read];
            _read.store((read + 1) % kCapacity, std::memory_order_release);
            return true;
        }

        void discard() noexcept
        {
            // Consumer operation; never reset a concurrently used producer index.
            Event event;
            for (std::size_t i = 0; i < kCapacity && pop(event); ++i) {}
        }

    private:
        std::array<Event, kCapacity> _events{};
        std::atomic<std::size_t> _read{ 0 }, _write{ 0 };
    };

    using PendingObjectLoads = PendingEvents<ObjectLoadEvent, 16384>;
    using PendingContainerChanges = PendingEvents<ContainerChangeEvent, 1024>;
}
