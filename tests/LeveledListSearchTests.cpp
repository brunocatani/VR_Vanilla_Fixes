// The replacement leveled list search against the engine's own algorithm: a recursion into every list entry, on
// every path, stopping at the first match. Both must give the same answer for every list and every form.
#include "LeveledListSearch.h"
#include <cstdio>
#include <random>
#include <vector>

namespace {
    struct Node;
    struct Form
    {
        std::uint32_t id = 0;
        Node*         list = nullptr;  // set when this form is a leveled list
    };
    struct Node
    {
        std::vector<Form*> entries;
    };
    struct Traits
    {
        using Node = ::Node;
        using Form = ::Form;
        static std::size_t count(const Node* n) { return n->entries.size(); }
        static const Form* form(const Node* n, std::size_t i) { return n->entries[i]; }
        static const Node* child(const Form* f) { return f->list; }
        static std::uint32_t id(const Form* f) { return f->id; }
    };

    // the engine's search (140340360 / 14033C300), with a visit counter
    bool engineContains(const Node* n, std::uint32_t target, std::uint64_t& visits)
    {
        ++visits;
        for (const auto* f : n->entries) {
            if (!f) continue;
            if (f->list ? engineContains(f->list, target, visits) : f->id == target) return true;
        }
        return false;
    }

    bool expect(const char* label, bool value)
    {
        if (!value) std::printf("FAIL: %s\n", label);
        return value;
    }
}

int main()
{
    bool ok = true;
    vvf::leveled::Scratch scratch;

    // random acyclic graphs in five layers, each list referencing lists of the layer below, repeated as leveled
    // lists weight entries (layers keep the reference recursion's path count small enough to run)
    std::mt19937 rng(1234);
    constexpr std::size_t kLayer = 40;
    for (int graph = 0; graph < 40 && ok; ++graph) {
        std::vector<Form> items(60);
        for (std::uint32_t i = 0; i < items.size(); ++i) items[i].id = 0x1000 + i;
        std::vector<Node> lists(5 * kLayer);
        std::vector<Form> listForms(lists.size());
        for (std::size_t l = 0; l < lists.size(); ++l) {
            listForms[l].id = 0x9000 + static_cast<std::uint32_t>(l);
            listForms[l].list = &lists[l];
            const int n = std::uniform_int_distribution<int>(0, 6)(rng);
            for (int e = 0; e < n; ++e) {
                const int kind = std::uniform_int_distribution<int>(0, 9)(rng);
                if (kind == 0) lists[l].entries.push_back(nullptr);
                else if (kind < 5 && l >= kLayer) {
                    const auto below = (l / kLayer - 1) * kLayer;
                    auto*      sub = &listForms[std::uniform_int_distribution<std::size_t>(below, below + kLayer - 1)(rng)];
                    const int repeats = std::uniform_int_distribution<int>(1, 3)(rng);
                    for (int r = 0; r < repeats; ++r) lists[l].entries.push_back(sub);
                } else {
                    lists[l].entries.push_back(&items[std::uniform_int_distribution<std::size_t>(0, items.size() - 1)(rng)]);
                }
            }
        }
        for (std::size_t l = 0; l < lists.size(); l += 7) {
            for (std::uint32_t target = 0x1000; target < 0x1000 + items.size() + 2; ++target) {
                std::uint64_t visits = 0;
                const bool expected = engineContains(&lists[l], target, visits);
                ok &= expect("same answer as the engine's recursion", vvf::leveled::contains<Traits>(&lists[l], target, scratch) == expected);
            }
            // a list's own form ID is never a match: the engine recurses into a list entry without comparing it
            std::uint64_t visits = 0;
            ok &= expect("list IDs are not matched", vvf::leveled::contains<Traits>(&lists[l], listForms[l].id, scratch) ==
                                                         engineContains(&lists[l], listForms[l].id, visits));
        }
    }

    // a chain of 40 lists, each holding the next three times: the engine walks 3^40 paths, the replacement 40 lists
    {
        std::vector<Node> chain(40);
        std::vector<Form> chainForms(chain.size());
        Form              leaf{ 0x42 };
        for (std::size_t i = 0; i < chain.size(); ++i) chainForms[i].list = &chain[i];
        for (std::size_t i = 0; i + 1 < chain.size(); ++i) chain[i].entries = { &chainForms[i + 1], &chainForms[i + 1], &chainForms[i + 1] };
        chain.back().entries = { &leaf };
        ok &= expect("deep repeated chain finds its leaf", vvf::leveled::contains<Traits>(&chain[0], 0x42, scratch));
        ok &= expect("deep repeated chain rejects a missing form", !vvf::leveled::contains<Traits>(&chain[0], 0x43, scratch));
    }

    // a list that reaches itself: the engine would recurse forever, the replacement ends
    {
        Node a, b;
        Form fa{ 1, &a }, fb{ 2, &b }, item{ 7 };
        a.entries = { &fb };
        b.entries = { &fa, &item };
        ok &= expect("cycle still finds its item", vvf::leveled::contains<Traits>(&a, 7, scratch));
        ok &= expect("cycle ends on a missing form", !vvf::leveled::contains<Traits>(&a, 8, scratch));
    }

    // more lists than the visited set's first table: it grows and keeps every earlier address
    {
        std::vector<Node> wide(5000);
        std::vector<Form> wideForms(wide.size());
        Node              root;
        Form              item{ 0x77 };
        for (std::size_t i = 0; i < wide.size(); ++i) {
            wideForms[i].list = &wide[i];
            root.entries.push_back(&wideForms[i]);
            if (i + 1 < wide.size()) wide[i].entries = { &wideForms[i + 1] };
        }
        wide.back().entries = { &item };
        ok &= expect("visited set grows past its first table", vvf::leveled::contains<Traits>(&root, 0x77, scratch));
        ok &= expect("a later search starts empty", vvf::leveled::contains<Traits>(&wide[4998], 0x77, scratch));
    }

    // inside a pass a repeated question is answered from the cache, with the same answer as a fresh search; the
    // cache keeps working past its first table size and starts empty in the next pass
    {
        std::vector<Node> lists(3000);
        std::vector<Form> listForms(lists.size()), items(lists.size());
        for (std::size_t i = 0; i < lists.size(); ++i) {
            items[i].id = static_cast<std::uint32_t>(i);
            listForms[i].list = &lists[i];
            lists[i].entries = { &items[i] };
            if (i > 0) lists[i].entries.push_back(&listForms[i - 1]);
        }
        vvf::leveled::PassCache pass;
        for (int round = 0; round < 2; ++round) {
            pass.enter();
            for (int repeat = 0; repeat < 3; ++repeat) {
                for (std::size_t i = 0; i < lists.size(); i += 3) {
                    for (const std::uint32_t target : { std::uint32_t(i / 2), std::uint32_t(i + 1) }) {
                        ok &= expect("cached answer equals a fresh search",
                            vvf::leveled::answer<Traits>(&lists[i], target, scratch, pass) == vvf::leveled::contains<Traits>(&lists[i], target, scratch));
                    }
                }
            }
            pass.leave();
            ok &= expect("pass closes", pass.depth == 0);
        }
        // outside a pass nothing is cached: a list edited between passes is searched again
        pass.enter();
        ok &= expect("answer before the edit", !vvf::leveled::answer<Traits>(&lists[0], 0x55, scratch, pass));
        pass.leave();
        Form added{ 0x55 };
        lists[0].entries.push_back(&added);
        ok &= expect("edit between passes is seen", vvf::leveled::answer<Traits>(&lists[0], 0x55, scratch, pass));
        pass.enter();
        ok &= expect("next pass starts without old answers", vvf::leveled::answer<Traits>(&lists[0], 0x55, scratch, pass));
        pass.leave();
    }

    if (ok) std::printf("LeveledListSearchTests passed\n");
    return ok ? 0 : 1;
}
