#pragma once
#include <Windows.h>
#include <spdlog/spdlog.h>
#include <atomic>
// Game and native preview owners can reach the same diagnostic. Reserve the
// reporting window without blocking either scene owner's callback.
#define VVF_SAMPLE_WARN(...) do { \
    static std::atomic<ULONGLONG> nextLog{0}; \
    const auto logTick = GetTickCount64(); \
    auto previous = nextLog.load(std::memory_order_relaxed); \
    if (logTick >= previous && nextLog.compare_exchange_strong(previous, logTick + 5000, std::memory_order_relaxed)) \
        spdlog::warn(__VA_ARGS__); \
} while (false)
