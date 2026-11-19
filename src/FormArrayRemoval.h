#pragma once
#include <bit>
#include <cstdint>
#include <immintrin.h>

namespace vvf::form_removal {
    inline constexpr std::uint32_t kNotFound = 0xFFFFFFFF;

    // Index of the first element equal to value, as the engine's own front-to-back scan finds it, comparing four
    // pointers per instruction. Reads only data[0, size). Needs AVX2 (install checks it).
    inline std::uint32_t firstIndexOf(const void* const* data, std::uint32_t size, const void* value) noexcept
    {
        const __m256i wanted = _mm256_set1_epi64x(static_cast<long long>(reinterpret_cast<std::uintptr_t>(value)));
        std::uint32_t i = 0;
        for (; i + 4 <= size; i += 4) {
            const __m256i block = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(data + i));
            const int     hits = _mm256_movemask_pd(_mm256_castsi256_pd(_mm256_cmpeq_epi64(block, wanted)));
            if (hits != 0) return i + static_cast<std::uint32_t>(std::countr_zero(static_cast<unsigned>(hits)));
        }
        for (; i < size; ++i) {
            if (data[i] == value) return i;
        }
        return kNotFound;
    }

    // Replaces the engine's remove-first-occurrence on the data handler's form arrays (1401298F0), called by
    // RemoveForm (1401168C0) for every form a stopping quest created. The forms sit at the end of their arrays, so
    // with a large load order each removal scanned the whole array one pointer at a time; quests stopping on a save
    // load spent seconds in it.
    bool install();
}
