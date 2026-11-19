#pragma once
#include <array>
#include <cstdint>
#include <cstring>

namespace vvf::code {
    // Replaces a whole engine function with ours: checks that the first 14 bytes are the expected original code,
    // then overwrites them with `jmp [rip+0]` to the replacement. Nothing jumps back into the original, so no
    // trampoline is needed. Fails closed (logged, untouched) when the bytes differ, for example because another
    // plugin already patched the function.
    inline bool replaceFunction(std::uintptr_t rva, const std::array<std::uint8_t, 14>& expected, const void* replacement,
        const char* name)
    {
        const auto target = REL::Module::get().base() + rva;
        if (std::memcmp(reinterpret_cast<const void*>(target), expected.data(), expected.size()) != 0) {
            spdlog::error("{} at {:X} has unexpected code (patched by another plugin?); not replaced", name, target);
            return false;
        }
        std::array<std::uint8_t, 14> jump{ 0xFF, 0x25, 0, 0, 0, 0 };
        const auto                   destination = reinterpret_cast<std::uintptr_t>(replacement);
        std::memcpy(jump.data() + 6, &destination, sizeof(destination));
        REL::safe_write(target, jump.data(), jump.size());
        return true;
    }

    // Checks that a call site is `call rel32` to the expected engine function before a hook rewrites it.
    inline bool callsTo(std::uintptr_t siteRva, std::uintptr_t calleeRva)
    {
        const auto site = REL::Module::get().base() + siteRva;
        if (*reinterpret_cast<const std::uint8_t*>(site) != 0xE8) return false;
        std::int32_t rel = 0;
        std::memcpy(&rel, reinterpret_cast<const void*>(site + 1), sizeof(rel));
        return site + 5 + static_cast<std::intptr_t>(rel) == REL::Module::get().base() + calleeRva;
    }
}
