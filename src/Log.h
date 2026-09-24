#pragma once
#include <Windows.h>
#include <spdlog/spdlog.h>
// These diagnostics are emitted only from the game thread.
#define VVF_SAMPLE_WARN(...) do { \
    static ULONGLONG nextLog = 0; \
    const auto logTick = GetTickCount64(); \
    if (logTick >= nextLog) { nextLog = logTick + 5000; spdlog::warn(__VA_ARGS__); } \
} while (false)
