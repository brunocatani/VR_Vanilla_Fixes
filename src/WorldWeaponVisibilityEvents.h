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

    // The native object-load source serializes callbacks under one lock
    // (140448C40). That is one logical producer, possibly on loading threads;
    // the game-frame consumer alone owns references and scene mutations.
    class PendingEvents
    {
    public:
        static constexpr std::size_t kCapacity = 16384;

        bool push(ObjectLoadEvent event) noexcept
        {
            const auto write = _write.load(std::memory_order_relaxed);
            const auto next = (write + 1) % kCapacity;
            if (next == _read.load(std::memory_order_acquire)) return false;
            _events[write] = event;
            _write.store(next, std::memory_order_release);
            return true;
        }

        bool pop(ObjectLoadEvent& event) noexcept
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
            ObjectLoadEvent event;
            for (std::size_t i = 0; i < kCapacity && pop(event); ++i) {}
        }

    private:
        std::array<ObjectLoadEvent, kCapacity> _events{};
        std::atomic<std::size_t> _read{ 0 }, _write{ 0 };
    };
}
