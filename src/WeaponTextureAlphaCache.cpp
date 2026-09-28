#include "WeaponTextureAlphaCache.h"
#include "Log.h"

#include "WeaponTextureSource.h"

#include <array>
#include <atomic>
#include <memory>
#include <thread>
#include <mutex>

namespace vvf::weapon_texture_alpha
{
    namespace
    {
        using Result = texture_alpha::Result;
        std::mutex s_access;
        std::atomic<std::uint64_t> s_completed{};
        class Cache
        {
        public:
            Cache() : _worker([this] { run(); }) {}
            ~Cache()
            {
                _stopping.store(true, std::memory_order_release);
                _wake.fetch_add(1, std::memory_order_release);
                _wake.notify_one();
                _worker.join();
            }

            Result query(std::string_view path)
            {
                // s_access serializes stable-slot admission by the game thread
                // and display owners. Callers try once and never block.
                const auto count = _count.load(std::memory_order_relaxed);
                for (std::size_t i = 0; i < count; ++i) {
                    if (path == _entries[i].path.data())
                        return _entries[i].result.load(std::memory_order_acquire);
                }
                if (count == _entries.size()) {
                    if (!_capacityReported) {
                        _capacityReported = true;
                        spdlog::warn( "Weapon texture alpha cache full: entries={}; unknown textures remain visible", count);
                    }
                    return Result::Unavailable;
                }
                auto& entry = _entries[count];
                std::copy(path.begin(), path.end(), entry.path.begin());
                _count.store(count + 1, std::memory_order_release);
                _wake.fetch_add(1, std::memory_order_release);
                _wake.notify_one();
                return Result::Pending;
            }

        private:
            void run() noexcept
            {
                std::size_t next = 0;
                while (!_stopping.load(std::memory_order_acquire)) {
                    const auto sequence = _wake.load(std::memory_order_acquire);
                    if (next == _count.load(std::memory_order_acquire)) {
                        if (_stopping.load(std::memory_order_acquire)) break;
                        _wake.wait(sequence, std::memory_order_acquire);
                        continue;
                    }
                    auto& entry = _entries[next++];
                    auto result = Result::Unavailable;
                    weapon_texture_source::Trace trace{};
                    try {
                        result = weapon_texture_source::inspect(entry.path.data(), _stopping, trace);
                        spdlog::info( "Weapon texture alpha: path='{}' result={} stage={} bytes={} resourceError={} archive={} chunks={} format={} dimensions={}x{}", entry.path.data(),
                            result == Result::Transparent ? "fully-transparent" : result == Result::Visible ? "has-visible-alpha" : "unavailable",
                            trace.stage, trace.bytes, trace.error, trace.archive, trace.chunks, trace.format, trace.width, trace.height);
                    } catch (const std::exception& error) {
                        spdlog::warn( "Weapon texture alpha failed: path='{}' reason='{}'", entry.path.data(), error.what());
                    } catch (...) {
                        spdlog::warn( "Weapon texture alpha failed: path='{}' reason=unknown", entry.path.data());
                    }
                    entry.result.store(result, std::memory_order_release);
                    s_completed.fetch_add(1, std::memory_order_release);
                }
            }

            struct Entry
            {
                std::array<char, 260> path{};
                std::atomic<Result> result{ Result::Pending };
            };
            std::array<Entry, 1024> _entries{};
            std::atomic<std::size_t> _count{ 0 };
            std::atomic<unsigned> _wake{ 0 };
            std::atomic<bool> _stopping{ false };
            bool _capacityReported = false;
            std::thread _worker;
        };

        // Lifetime is explicit: Runtime initialization/shutdown, on the game
        // thread. A stop joins the worker before resource service ownership ends.
        std::unique_ptr<Cache> s_cache;
    }

    void start()
    {
        const std::lock_guard lock(s_access);
        if (s_cache) return;
        try {
            s_cache = std::make_unique<Cache>();
        } catch (const std::exception& error) {
            spdlog::error( "Weapon texture alpha worker unavailable: {}", error.what());
        } catch (...) {
            spdlog::error( "Weapon texture alpha worker unavailable: unknown exception");
        }
    }

    void stop() { const std::lock_guard lock(s_access); s_cache.reset(); }
    std::uint64_t revision() { return s_completed.load(std::memory_order_acquire); }

    Result query(std::string_view sourcePath)
    {
        if (sourcePath.empty()) return Result::Unavailable;
        std::array<char, 260> path{};
        std::string_view prefix = "textures/";
        const auto normalized = [](char c) {
            if (c == '\\') return '/';
            return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
        };
        bool hasPrefix = sourcePath.size() >= prefix.size();
        for (std::size_t i = 0; hasPrefix && i < prefix.size(); ++i)
            hasPrefix &= normalized(sourcePath[i]) == prefix[i];
        if (hasPrefix) sourcePath.remove_prefix(prefix.size());
        if (prefix.size() + sourcePath.size() >= path.size()) return Result::Unavailable;
        std::copy(prefix.begin(), prefix.end(), path.begin());
        for (std::size_t i = 0; i < sourcePath.size(); ++i) path[prefix.size() + i] = normalized(sourcePath[i]);
        const std::unique_lock lock(s_access, std::try_to_lock);
        if (!lock) return Result::Retry;
        return s_cache ? s_cache->query({ path.data(), prefix.size() + sourcePath.size() }) : Result::Unavailable;
    }
}
