#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace vvf::leveled {
    // Addresses of the lists one search has already queued. Each slot records the number of the search that wrote
    // it, so starting the next search is one increment instead of clearing the table.
    class VisitedSet
    {
    public:
        void begin() noexcept
        {
            used_ = 0;
            if (++search_ == 0) {
                std::ranges::fill(slots_, Slot{});
                search_ = 1;
            }
        }

        // true when the address was not in this search yet
        bool insert(const void* key)
        {
            if ((used_ + 1) * 2 > slots_.size()) grow();
            return place(key);
        }

    private:
        struct Slot
        {
            const void*   key = nullptr;
            std::uint32_t search = 0;
        };

        bool place(const void* key) noexcept
        {
            const auto mask = slots_.size() - 1;
            auto       i = (reinterpret_cast<std::uintptr_t>(key) >> 4) * 0x9E3779B97F4A7C15ull & mask;
            while (slots_[i].search == search_) {
                if (slots_[i].key == key) return false;
                i = (i + 1) & mask;
            }
            slots_[i] = { key, search_ };
            ++used_;
            return true;
        }

        void grow()
        {
            std::vector<Slot> old(slots_.size() * 2);
            old.swap(slots_);
            used_ = 0;
            for (const auto& slot : old) {
                if (slot.search == search_) place(slot.key);
            }
        }

        std::vector<Slot> slots_ = std::vector<Slot>(1024);  // power of two
        std::size_t       used_ = 0;
        std::uint32_t     search_ = 0;
    };

    struct Scratch
    {
        VisitedSet               visited;
        std::vector<const void*> pending;
    };

    // Whether a leveled list holds the form with this ID at any depth. The engine's own search answers the same
    // question by recursing into every entry that is a list, on every path, without remembering lists it has already
    // searched; a list referenced repeatedly at several levels (how leveled lists express weight) is then searched
    // once per path, which grows with the product of the repeat counts. A list already searched without a match
    // cannot match the next time either, so each list is searched once here and the answer is the same.
    //
    // Traits: Node (a list), Form, count(node), form(node, i) (may be null), child(form) (the form's list, or null
    // when it is not a list), id(form).
    template <class Traits>
    bool contains(const typename Traits::Node* root, std::uint32_t target, Scratch& scratch)
    {
        scratch.visited.begin();
        scratch.pending.clear();
        scratch.visited.insert(root);
        scratch.pending.push_back(root);
        while (!scratch.pending.empty()) {
            const auto* list = static_cast<const typename Traits::Node*>(scratch.pending.back());
            scratch.pending.pop_back();
            const std::size_t count = Traits::count(list);
            for (std::size_t i = 0; i < count; ++i) {
                const auto* form = Traits::form(list, i);
                if (!form) continue;
                if (const auto* sub = Traits::child(form)) {
                    if (scratch.visited.insert(sub)) scratch.pending.push_back(sub);
                } else if (Traits::id(form) == target) {
                    return true;
                }
            }
        }
        return false;
    }

    // Replaces the engine's search (140340360 and its recursion 14033C300) for every caller.
    bool install();
    // temporary: logs and resets the call-pattern trace
    void reportTrace(const char* phase);
}
