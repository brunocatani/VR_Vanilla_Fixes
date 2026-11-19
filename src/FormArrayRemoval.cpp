#include "FormArrayRemoval.h"
#include "CodePatch.h"
#include <cstddef>
#include <intrin.h>

namespace vvf::form_removal {
    namespace {
        // BSTArray<TESForm*> as 1401298F0 reads it: data at +0, size at +0x10; the size field is also the array base
        // the engine's move helper takes.
        struct FormArray
        {
            const void**  data;
            std::uint32_t capacity;
            std::uint32_t pad;
            std::uint32_t size;
        };
        static_assert(offsetof(FormArray, size) == 0x10);

        // 141B93690: memmove_s(data + dst * size, count * size, data + src * size, count * size)
        using Move = void (*)(void* base, const void** data, std::uint32_t dst, std::uint32_t src, std::uint32_t count, std::uint32_t elementSize);
        Move engineMove = nullptr;

        // The engine's contract: remove the first element equal to *value, keeping the order of the rest; true when
        // one was removed. Runs on the caller's thread with the caller's locking, like the original.
        bool removeFirst(FormArray* array, const void* const* value) noexcept
        {
            const std::uint32_t size = array->size;
            if (size == 0) return false;
            const std::uint32_t index = firstIndexOf(array->data, size, *value);
            if (index == kNotFound) return false;
            if (size == 1) {
                if (array->data) array->size = 0;
            } else {
                engineMove(&array->size, array->data, index, index + 1, size - index - 1, 8);
                --array->size;
            }
            return true;
        }

        bool hasAvx2() noexcept
        {
            int info[4]{};
            __cpuid(info, 1);
            const bool osSavesYmm = (info[2] & (1 << 27)) && (info[2] & (1 << 28)) && (_xgetbv(0) & 0x6) == 0x6;
            __cpuidex(info, 7, 0);
            return osSavesYmm && (info[1] & (1 << 5));
        }

        constexpr std::uintptr_t kRemoveRva = 0x1298F0, kMoveRva = 0x1B93690;
        // mov [rsp+8],rbx; mov [rsp+10h],rsi; push rdi; sub rsp,30h (first three bytes)
        constexpr std::array<std::uint8_t, 14> kRemovePrologue{ 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89,
                                                                0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC };
        // mov ecx,[rsp+30h]; mov eax,[rsp+28h]
        constexpr std::array<std::uint8_t, 8> kMovePrologue{ 0x8B, 0x4C, 0x24, 0x30, 0x8B, 0x44, 0x24, 0x28 };
    }

    bool install()
    {
        if (!hasAvx2()) {
            spdlog::warn("CPU without AVX2; form removal keeps the engine's scan");
            return false;
        }
        const auto move = REL::Module::get().base() + kMoveRva;
        if (std::memcmp(reinterpret_cast<const void*>(move), kMovePrologue.data(), kMovePrologue.size()) != 0) {
            spdlog::error("Array move helper at {:X} has unexpected code; form removal not replaced", move);
            return false;
        }
        engineMove = reinterpret_cast<Move>(move);
        if (!code::replaceFunction(kRemoveRva, kRemovePrologue, reinterpret_cast<const void*>(&removeFirst), "Form removal")) return false;
        spdlog::info("Form removal replaced: data handler arrays are scanned four entries per step");
        return true;
    }
}
