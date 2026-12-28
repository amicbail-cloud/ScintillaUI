#include "PluginState.h"
#include "LockOn.h"
#include <algorithm>

namespace Scintilla::Plugin {
PrismaView g_view = 0;
bool domReady = false, dataReady = false, session = false, displaying = false;
bool realMenuPaused = false, replayPaused = false, settingsDirty = true;
std::atomic<bool> toggleRequested{false};
std::atomic<unsigned> generation{0};
std::size_t perfSends = 0, perfBytes = 0;
double perfSendMs = 0, perfSendMaxMs = 0;
Scintilla::Replay replay;

namespace {
bool hookedMenus = false;
bool waitingForPrismaLogged = false;
Clock::time_point nextViewAttempt{};
std::shared_ptr<spdlog::logger> messageLog;
std::jthread scheduler;
}

bool ViewValid() { return api && g_view && api->IsValid(g_view); }

void Guard(const std::function<void()>& task) noexcept {
    try { task(); }
    catch (const std::exception& e) { spdlog::error("Scintilla task failed: {}", e.what()); }
    catch (...) { spdlog::error("Scintilla task failed with an unknown exception"); }
}
bool Queue(std::function<void()> task) {
    if (!api) return false;
    const auto* tasks = F4SE::GetTaskInterface();
    if (!tasks) {
        spdlog::error("F4SE task interface unavailable; cannot schedule HUD work");
        return false;
    }
    tasks->AddTask([task = std::move(task)] { Guard(task); });
    return true;
}

void Send(const Json& message) {
    if (!domReady || !ViewValid()) return;
    const auto serialized = message.dump(-1, ' ', false, Json::error_handler_t::replace);
    if (options.perfLog) {
        const auto begin = Clock::now();
        api->InteropCall(g_view, "hudUpdate", serialized.c_str());
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
        ++perfSends;
        perfBytes += serialized.size();
        perfSendMs += ms;
        perfSendMaxMs = std::max(perfSendMaxMs, ms);
    } else api->InteropCall(g_view, "hudUpdate", serialized.c_str());
    if (messageLog) messageLog->debug("{}", serialized);
}

namespace {
constexpr const char* kReplacedWidgets[] = {"HUDPlayerHealthMeter", "HUDActionPointMeter", "HUDRadiationMeter",
    "HUDExperienceMeter", "HUDCompass", "HUDAmmoCounter", "HUDExplosiveAmmoCounter", "HUDActiveEffectsDisplay",
    "HUDQuickContainer", "HUDEnemyHealthMeter", "HUDStealthMeter"};
constexpr const char* kQuestWidgets[] = {"HUDQuestUpdates", "HUDObjectiveUpdates", "HUDQuestVaultBoy"};
bool suppressed = false;
bool questsSuppressed = false;
void SetWidgets(const char* const* list, std::size_t count, bool on, int bit0) {
    for (std::size_t i = 0; i < count; ++i) {
        if ((options.keepWidgetMask >> (bit0 + static_cast<int>(i))) & 1) continue;
        if (std::string_view{list[i]} == "HUDCompass") continue;
#if defined(SCINTILLA_AE)
        const std::string_view widget{list[i]};
        if ((widget == "HUDCompass" && !Scintilla::AE::Enabled("bCompass")) ||
            (widget == "HUDActiveEffectsDisplay" && !Scintilla::AE::Enabled("bEffects")) ||
            (widget == "HUDQuickContainer" && !Scintilla::AE::Enabled("bQuickLoot")) ||
            (widget == "HUDEnemyHealthMeter" && !Scintilla::AE::Enabled("bTarget"))) continue;
#endif
        const bool ok = api->SuppressHUDWidget(list[i], on);
        spdlog::info("{} vanilla {}: {}", on ? "Hiding" : "Restoring", list[i], ok ? "ok" : "refused");
    }
}
}

void SetSuppressed(bool on, bool quests) {
#if defined(SCINTILLA_AE)
    AE_GATE("bHideVanilla", );
#endif
    on = on && options.hideVanilla && options.hideWidgets;
    quests = quests && on;
    if (!api) return;
    if (on != suppressed) { SetWidgets(kReplacedWidgets, std::size(kReplacedWidgets), on, 0); suppressed = on; }
    if (quests != questsSuppressed) { SetWidgets(kQuestWidgets, std::size(kQuestWidgets), quests, static_cast<int>(std::size(kReplacedWidgets))); questsSuppressed = quests; }
}

namespace {
void HideReplay() {
    replay.Stop();
    displaying = false;
    replayPaused = false;
    realMenuPaused = false;
    toggleRequested.store(false);
    if (ViewValid()) {
        api->Hide(g_view);
        api->Destroy(g_view);
    }
    g_view = 0;
    domReady = false;
    if (dataReady) CreateView();
}
}

void RestoreNativeHud() {
    Scintilla::Live::ResetNativeHud();
    nativeHudActive = false;
    nativeRestorePending = true;
    Scintilla::Live::RequestNativeHud({});
}
void EndSession() {
    generation.fetch_add(1);
    session = false;
    StopLive();
    CloseTransfer();
    SlowTimeTick();
    SetSuppressed(false);
    RestoreNativeHud();
    messagesBaseline = false;
    HideReplay();
}

namespace {
void ConsoleMessage(PrismaView source, PRISMA_UI_API::ConsoleMessageLevel level, const char* message) noexcept {
    try {
        if (level == PRISMA_UI_API::ConsoleMessageLevel::Error) {
            spdlog::error("Prisma view {}: {}", source, message ? message : "");
        }
    } catch (...) {}
}

void DomReady(PrismaView readyView) noexcept {
    try {
        Queue([readyView] {
            if (readyView != g_view || !ViewValid() || !dataReady) return;
            domReady = true;
            StopLive();
            api->SetViewRole(g_view, PRISMA_UI_API::ViewRole::kWidget);
            api->RegisterConsoleCallback(g_view, ConsoleMessage);
            api->Hide(g_view);
            SendSettings();
            spdlog::info("HUD DOM ready; Ctrl+F10 replays after loading a save");
        });
    } catch (...) {}
}
}

void CreateView() {
    if (!dataReady || ViewValid()) return;
    const auto now = Clock::now();
    if (now < nextViewAttempt) return;
    nextViewAttempt = now + std::chrono::seconds(1);
    domReady = false;
    displaying = false;
    replay.Stop();
    g_view = api->CreateView("ScintillaUI/index.html", DomReady);
    if (!g_view) {
        if (!waitingForPrismaLogged) {
            spdlog::info("Waiting for PrismaUI initialization before creating HUD view");
            waitingForPrismaLogged = true;
        }
        return;
    }
    waitingForPrismaLogged = false;
    api->SetViewRole(g_view, PRISMA_UI_API::ViewRole::kWidget);
    api->Hide(g_view);
    spdlog::info("HUD view created: {}", g_view);
}

constexpr const char* kBlockingMenus[] = {"MainMenu", "LoadingMenu", "FaderMenu", "PauseMenu", "Console", "PipboyMenu",
    "ContainerMenu", "BarterMenu", "TerminalMenu", "ExamineMenu", "LockpickingMenu", "LevelUpMenu",
    "SleepWaitMenu", "LooksMenu", "BookMenu", "SPECIALMenu", "CreditsMenu", "CookingMenu",
    "PowerArmorModMenu"};

bool BlockingMenu() {
    const auto* ui = RE::UI::GetSingleton();
    if (!ui) return true;
    for (const auto* name : kBlockingMenus) if (ui->GetMenuOpen(RE::BSFixedString(name))) return true;
    return api->IsAnyPanelVisible(g_view);
}

void ToggleReplay() {
    if (!session || !domReady || !ViewValid() || BlockingMenu()) return;
    if (displaying) {
        HideReplay();
        spdlog::info("Replay hidden");
        return;
    }
    const auto path = "Data/F4SE/Plugins/ScintillaUI/replay.jsonl";
    std::ifstream file(path, std::ios::binary);
    if (!file) { spdlog::error("Replay file unavailable: {}", path); return; }
    const auto bytes = std::filesystem::file_size(path);
    if (bytes > 4 * 1024 * 1024) { spdlog::error("Replay exceeds 4 MiB limit"); return; }
    std::ifstream schemaFile("Data/F4SE/Plugins/ScintillaUI/hud-messages.schema.json");
    if (!schemaFile) { spdlog::error("Replay schema unavailable; reinstall ScintillaUI"); return; }
    const auto schema = Json::parse(schemaFile, nullptr, false);
    if (!schema.is_object()) { spdlog::error("Replay schema is invalid; reinstall ScintillaUI"); return; }
    auto loaded = Scintilla::ReadReplay(file, schema);
    if (!loaded.errors.empty()) {
        for (const auto& error : loaded.errors) spdlog::error("Replay rejected: {}", error);
        return;
    }
    spdlog::info("Starting replay: {} messages", loaded.messages.size());
    Send(Json{{"reset", true}, {"paused", false}});
    SendSettings();
    replayPaused = false;
    realMenuPaused = false;
    replay.Start(std::move(loaded.messages), Clock::now());
    displaying = true;
    api->Show(g_view);
}

Scintilla::Curtain hudCurtain;

namespace {
bool CurtainWanted() { return options.live && options.hideVanilla; }

// Simply not drawing the game's HUD leaves nothing to put back afterwards.
struct HudDisplay {
    static void Thunk(RE::HUDMenu* menu) {
        if (!hudCurtain.Up()) original(menu);
    }
    static inline REL::Relocation<decltype(Thunk)> original;
    static void Install() {
        REL::Relocation<std::uintptr_t> table{RE::HUDMenu::VTABLE[0]};
        original = table.write_vfunc(0x6, Thunk);
    }
};

class MenuWatch final : public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event,
                                         RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override {
        Guard([&] {
            const std::string name(event.menuName.c_str());
            const bool opening = event.opening;
            if (opening && (name == "LoadingMenu" || name == "FaderMenu") && CurtainWanted()) hudCurtain.Raise();
            if (opening && name == "MainMenu") hudCurtain.Drop();
            // Closing a menu brings back bits of the game's HUD for a moment, so cover until ours has hidden them again.
            if (!opening && name != "MainMenu" && CurtainWanted() &&
                std::any_of(std::begin(kBlockingMenus), std::end(kBlockingMenus), [&](const char* menu) { return name == menu; }))
                hudCurtain.Raise();
            if (opening && name == "LoadingMenu") {
                Scintilla::Live::ResetNativeHud();
                Scintilla::Mods::SetEventCapture(false);
                Scintilla::Mines::SetEventCapture(false);
            }
            if (opening && (name == "LoadingMenu" || name == "FaderMenu") && ViewValid()) {
                api->Hide(g_view);
                liveShown = false;
                realMenuPaused = true;
            }
            Queue([name, opening] {
                if (name == "PauseMenu" && !opening) settingsDirty = true;
                if (name == "SleepWaitMenu" && !opening) Scintilla::Live::ClearSurvivalMessage("rest");
                if (name == "MainMenu" && opening) EndSession();
            });
        });
        return RE::BSEventNotifyControl::kContinue;
    }
} menuWatch;
}

void HandleMessage(F4SE::MessagingInterface::Message* message) {
    if (!message) return;
    Guard([&] {
        using Messaging = F4SE::MessagingInterface;
        if (message->type == Messaging::kPostLoad) {
            const auto ini = ReadIni("Data/F4SE/Plugins/ScintillaUI.ini");
            if (const auto it = ini.find("bLiveHud"); it != ini.end()) options.live = it->second != 0;
            if (const auto it = ini.find("bHideVanillaMeters"); it != ini.end()) options.hideVanilla = it->second != 0;
            if (const auto it = ini.find("iLocationMarkerMeters"); it != ini.end()) options.locationMeters = std::max(0, it->second);
            if (const auto it = ini.find("bHideVanillaWidgets"); it != ini.end()) options.hideWidgets = it->second != 0;
            if (const auto it = ini.find("bHideVanillaText"); it != ini.end()) options.hideText = it->second != 0;
            if (const auto it = ini.find("bHideVanillaCrosshair"); it != ini.end()) options.hideCrosshair = it->second != 0;
            if (const auto it = ini.find("bHideVanillaFlashlight"); it != ini.end()) options.hideFlashlight = it->second != 0;
            if (const auto it = ini.find("iKeepVanillaWidgetMask"); it != ini.end()) options.keepWidgetMask = std::max(0, it->second);
            if (const auto it = ini.find("bEngineQuestData"); it != ini.end()) options.engineQuests = it->second != 0;
            if (const auto it = ini.find("bEngineProbe"); it != ini.end()) options.engineProbe = it->second != 0;
            if (const auto it = ini.find("bMessageLog"); it != ini.end()) options.messageLog = it->second != 0;
            if (const auto it = ini.find("bPerfLog"); it != ini.end()) options.perfLog = it->second != 0;
            spdlog::info("Options: live HUD {}, hide vanilla meters {} (widgets {}, text {}, crosshair {}, flashlight {}, keep mask {})",
                         options.live, options.hideVanilla, options.hideWidgets, options.hideText, options.hideCrosshair,
                         options.hideFlashlight, options.keepWidgetMask);
            if (options.messageLog) {
                messageLog = spdlog::rotating_logger_mt("ScintillaMessages", "Data/F4SE/Plugins/ScintillaUI/messages.jsonl", 2 * 1024 * 1024, 2);
                messageLog->set_pattern("%v");
                messageLog->set_level(spdlog::level::debug);
                messageLog->flush_on(spdlog::level::debug);
            }
            api = PRISMA_UI_API::RequestPluginAPI<API>();
            if (!api) spdlog::warn("PrismaUI V12 unavailable; ScintillaUI disabled");
            else spdlog::info("Connected to PrismaUI V12 (ABI 139)");
            return;
        }
        if (!api) return;
        switch (message->type) {
        case Messaging::kGameDataReady: {
            const bool ready = message->data != nullptr;
            Queue([ready] {
                dataReady = ready;
                if (!ready) {
                    EndSession();
                    if (ViewValid()) api->Destroy(g_view);
                    g_view = 0;
                    domReady = false;
                    return;
                }
                if (!hookedMenus) {
                    if (auto* ui = RE::UI::GetSingleton()) {
                        ui->RegisterSink<RE::MenuOpenCloseEvent>(&menuWatch);
                        RegisterHitWatch();
                        HudDisplay::Install();
                        hookedMenus = true;
                    }
                }
                Scintilla::Live::LogXpSettings();
                Scintilla::Mods::Resolve();
                Scintilla::QuickLootFirst::DataReady();
                Scintilla::Mods::RegisterSinks();
                Scintilla::Mines::RegisterSinks();
                InstallLockOn();
                Scintilla::Pipboy::Start("Data/F4SE/Plugins/ScintillaUI/pipboy-tree.json");
                CreateView();
                if (!scheduler.joinable()) scheduler = std::jthread(Poll);
            });
            break;
        }
        case Messaging::kPreLoadGame:
            if (CurtainWanted()) hudCurtain.Raise();
            Scintilla::Live::SetNativeHudLoading(true);
            generation.fetch_add(1);
            Scintilla::Mods::SetEventCapture(false);
            Scintilla::Mines::SetEventCapture(false);
            Queue([] { ResetLockOn(); EndSession(); });
            break;
        case Messaging::kPostLoadGame: {
            const bool success = message->data != nullptr;
            Queue([success] {
                EndSession();
                session = success;
                Scintilla::Live::SetNativeHudLoading(!success);
                if (session) CreateView();
                spdlog::info("Save load {}; replay {}", success ? "succeeded" : "failed", success ? "available" : "disabled");
            });
            break;
        }
        case Messaging::kNewGame:
            if (CurtainWanted()) hudCurtain.Raise();
            Queue([] { EndSession(); session = true; Scintilla::Live::SetNativeHudLoading(false); CreateView(); });
            break;
        default: break;
        }
    });
}
}
