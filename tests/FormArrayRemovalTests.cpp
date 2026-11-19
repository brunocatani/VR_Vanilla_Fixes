// The four-at-a-time scan against the engine's own front-to-back scan (1401298F0): same first index for every
// position, length and duplicate pattern, never reading past the array.
#include "FormArrayRemoval.h"
#include <cstdio>
#include <vector>

namespace {
    std::uint32_t engineScan(const void* const* data, std::uint32_t size, const void* value)
    {
        for (std::uint32_t i = 0; i < size; ++i) {
            if (data[i] == value) return i;
        }
        return vvf::form_removal::kNotFound;
    }

    bool expect(const char* label, bool value)
    {
        if (!value) std::printf("FAIL: %s\n", label);
        return value;
    }
}

int main()
{
    bool                     ok = true;
    std::vector<int>         objects(64);
    const void*              missing = &ok;
    for (std::uint32_t size = 0; size <= 40 && ok; ++size) {
        // a guard element after the array that matches: the scan must not read it
        std::vector<const void*> data(size + 1);
        for (std::uint32_t i = 0; i < size; ++i) data[i] = &objects[i % 64];
        data[size] = missing;
        ok &= expect("value past the end is not found", vvf::form_removal::firstIndexOf(data.data(), size, missing) == vvf::form_removal::kNotFound);
        for (std::uint32_t at = 0; at < size; ++at) {
            ok &= expect("same first index as the engine", vvf::form_removal::firstIndexOf(data.data(), size, data[at]) == engineScan(data.data(), size, data[at]));
        }
        // duplicates: the first of them wins
        if (size >= 6) {
            data[size - 1] = data[2];
            ok &= expect("first duplicate wins", vvf::form_removal::firstIndexOf(data.data(), size, data[2]) == 2);
        }
    }
    if (ok) std::printf("FormArrayRemovalTests passed\n");
    return ok ? 0 : 1;
}
