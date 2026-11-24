#include "F4SEPapyrusFixes.h"
#include "FormArrayRemoval.h"
#include "LeveledListSearch.h"
#include "Runtime.h"
#include "WorkbenchVisibility.h"
#include <spdlog/sinks/basic_file_sink.h>
#include <ShlObj.h>

namespace {
    using Pump = bool (*)(void*, float, std::uint32_t);
    Pump activePump = nullptr, pausedPump = nullptr;
    bool pumpActive(void* queue, float seconds, std::uint32_t count)
    {
        const auto result = activePump(queue, seconds, count);
        vvf::update();
        return result;
    }
    bool pumpPaused(void* queue, float seconds, std::uint32_t count)
    {
        const auto result = pausedPump(queue, seconds, count);
        vvf::update();
        return result;
    }
    bool installPump()
    {
        // VR main-thread queue calls: 140D8635E (active) / 140D845E3
        // (paused). Both pass RCX queue, XMM1 timeout, R8D count to
        // 140DA87C0, also verified by 140D853D0 and the callee prologue.
        // Chaining the existing call preserves F4SE's task pump at its target.
        const auto base = REL::Module::get().base();
        const std::uintptr_t sites[]{ base + 0xD8635E, base + 0xD845E3 };
        for (auto site : sites) {
            if (*reinterpret_cast<const std::uint8_t*>(site) != 0xE8) {
                spdlog::error("Unsupported game update call at {:X}; patch disabled", site);
                return false;
            }
        }
        auto& trampoline = F4SE::GetTrampoline();
        activePump = reinterpret_cast<Pump>(trampoline.write_call<5>(sites[0], &pumpActive));
        pausedPump = reinterpret_cast<Pump>(trampoline.write_call<5>(sites[1], &pumpPaused));
        return true;
    }
    void onMessage(F4SE::MessagingInterface::Message* message)
    {
        try {
            switch (message->type) {
            case F4SE::MessagingInterface::kGameLoaded: {
                const auto settings = vvf::loadSettings();
                if (!settings.weaponMaterialVisibility && !settings.recoilRecovery) {
                    spdlog::info("Both fixes disabled; no update hooks or feature workers installed");
                    break;
                }
                if (!vvf::install(settings) || !installPump()) spdlog::error("VR Vanilla Fixes initialization failed");
                else if (settings.weaponMaterialVisibility) (void)vvf::workbench::install();
                break;
            }
            case F4SE::MessagingInterface::kPreLoadGame: vvf::endSession(); break;
            case F4SE::MessagingInterface::kPostLoadGame:
            case F4SE::MessagingInterface::kNewGame: vvf::beginSession(); break;
            default: break;
            }
        } catch (const std::exception& e) { spdlog::error("Lifecycle failure: {}", e.what()); }
        catch (...) { spdlog::error("Lifecycle failure"); }
    }
}

extern "C" __declspec(dllexport) bool F4SEAPI F4SEPlugin_Query(const F4SE::QueryInterface* query, F4SE::PluginInfo* info)
{
    info->infoVersion = F4SE::PluginInfo::kVersion;
    info->name = "VRVanillaFixes";
    info->version = 1;
    // F4SEVR 0.6.21 reports its flat-compatible loader version. The
    // executable version is checked independently; these domains differ.
    try {
        return !query->IsEditor() && query->RuntimeVersion() == REL::Version(1, 10, 138, 0) &&
            REL::Module::get().version() == REL::Version(1, 2, 72, 0);
    } catch (...) { return false; }
}
extern "C" __declspec(dllexport) bool F4SEAPI F4SEPlugin_Load(const F4SE::LoadInterface* load)
{
    try {
        F4SE::Init(load, false);
        PWSTR documents = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &documents))) return false;
        const auto path = std::filesystem::path(documents) / "My Games/Fallout4VR/F4SE/VRVanillaFixes.log";
        CoTaskMemFree(documents);
        std::filesystem::create_directories(path.parent_path());
        auto log = spdlog::basic_logger_mt("VRVanillaFixes", path.string(), true);
        spdlog::set_default_logger(log);
        spdlog::set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v");
        spdlog::flush_on(spdlog::level::info);
        spdlog::info("VR Vanilla Fixes 1.0.0: global equipped and loose weapon material culling");
        // One trampoline for every call-site hook of the plugin (14 bytes each): the game update pump (2), workbench
        // culling (1), the weapon value passes (6).
        F4SE::AllocTrampoline(192);
        // Before the data load: the game searches leveled lists in its weapon value passes right after loading its
        // data, and stops quests (removing the forms they created) on every save load.
        (void)vvf::leveled::install();
        (void)vvf::form_removal::install();
        vvf::f4se_papyrus::verifyEngineCode();
        const auto* papyrus = F4SE::GetPapyrusInterface();
        if (!papyrus || !papyrus->Register(vvf::f4se_papyrus::bind)) {
            spdlog::error("F4SE Papyrus registration failed; F4SE ApplyMaterialSwap is not replaced");
        }
        const auto* messaging = F4SE::GetMessagingInterface();
        return messaging && messaging->RegisterListener(onMessage);
    } catch (...) { return false; }
}
