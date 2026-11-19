#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace vvf::leveled {
    // Open-addressing hash table whose slots record the number of the round that wrote them, so starting the next
    // round is one increment instead of clearing the table.
    template <class Key, class Value, class Hash>
    class StampedTable
    {
    public:
        void begin() noexcept
        {
            used_ = 0;
            if (++round_ == 0) {
                std::ranges::fill(slots_, Slot{});
                round_ = 1;
            }
        }

        const Value* find(const Key& key) const noexcept
        {
            const auto mask = slots_.size() - 1;
            for (auto i = Hash{}(key) & mask; slots_[i].round == round_; i = (i + 1) & mask) {
                if (slots_[i].key == key) return &slots_[i].value;
            }
            return nullptr;
        }

        // false when the key was already in this round (its value is kept)
        bool insert(const Key& key, const Value& value)
        {
            if ((used_ + 1) * 2 > slots_.size()) grow();
            return place(key, value);
        }

        std::size_t capacity() const noexcept { return slots_.size(); }

        // back to the first table size, giving the memory of a grown table back
        void shrink()
        {
            std::vector<Slot>(kFirstSize).swap(slots_);
            used_ = 0;
            round_ = 0;
        }

    private:
        static constexpr std::size_t kFirstSize = 1024;  // power of two

        struct Slot
        {
            Key           key{};
            Value         value{};
            std::uint32_t round = 0;
        };

        bool place(const Key& key, const Value& value) noexcept
        {
            const auto mask = slots_.size() - 1;
            auto       i = Hash{}(key) & mask;
            while (slots_[i].round == round_) {
                if (slots_[i].key == key) return false;
                i = (i + 1) & mask;
            }
            slots_[i] = { key, value, round_ };
            ++used_;
            return true;
        }

        void grow()
        {
            std::vector<Slot> old(slots_.size() * 2);
            old.swap(slots_);
            used_ = 0;
            for (const auto& slot : old) {
                if (slot.round == round_) place(slot.key, slot.value);
            }
        }

        std::vector<Slot> slots_ = std::vector<Slot>(kFirstSize);
        std::size_t       used_ = 0;
        std::uint32_t     round_ = 0;
    };

    struct PointerHash
    {
        std::size_t operator()(const void* p) const noexcept
        {
            return static_cast<std::size_t>((reinterpret_cast<std::uintptr_t>(p) >> 4) * 0x9E3779B97F4A7C15ull);
        }
    };

    struct Question
    {
        const void*   list = nullptr;
        std::uint32_t form = 0;
        bool          operator==(const Question&) const = default;
    };
    struct QuestionHash
    {
        std::size_t operator()(const Question& q) const noexcept { return PointerHash{}(q.list) ^ q.form * 0xC2B2AE3D27D4EB4Full; }
    };
    struct Empty
    {};

    using VisitedSet = StampedTable<const void*, Empty, PointerHash>;
    using AnswerCache = StampedTable<Question, bool, QuestionHash>;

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
        scratch.visited.insert(root, {});
        scratch.pending.push_back(root);
        while (!scratch.pending.empty()) {
            const auto* list = static_cast<const typename Traits::Node*>(scratch.pending.back());
            scratch.pending.pop_back();
            const std::size_t count = Traits::count(list);
            for (std::size_t i = 0; i < count; ++i) {
                const auto* form = Traits::form(list, i);
                if (!form) continue;
                if (const auto* sub = Traits::child(form)) {
                    if (scratch.visited.insert(sub, {})) scratch.pending.push_back(sub);
                } else if (Traits::id(form) == target) {
                    return true;
                }
            }
        }
        return false;
    }

    // The engine's weapon value passes ask the same question many times (every NPC sharing a list asks it again):
    // 14.5 million lookups for 560 thousand distinct (list, form) questions in a large load order. Inside one pass
    // nothing edits a leveled list, so the first answer to a question stands for the rest of the pass. A pass opens
    // with enter() and closes with leave(); outside a pass every lookup searches.
    struct PassCache
    {
        int         depth = 0;
        AnswerCache answers;

        void enter() noexcept
        {
            if (depth++ == 0) answers.begin();
        }
        void leave()
        {
            // the data load pass grows the table to millions of slots; the per-weapon passes stay small
            if (--depth == 0 && answers.capacity() > 65536) answers.shrink();
        }
    };

    template <class Traits>
    bool answer(const typename Traits::Node* root, std::uint32_t target, Scratch& scratch, PassCache& pass)
    {
        if (pass.depth == 0) return contains<Traits>(root, target, scratch);
        const Question question{ root, target };
        if (const auto* known = pass.answers.find(question)) return *known;
        const bool result = contains<Traits>(root, target, scratch);
        pass.answers.insert(question, result);
        return result;
    }

    // Replaces the engine's search (140340360 and its recursion 14033C300) for every caller, and marks the engine's
    // weapon value passes so lookups inside them reuse their answers.
    bool install();
}
