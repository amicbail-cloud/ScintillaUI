// Wasteland Instinct: third person lock-on, movement, cover, head tracking and selection.
#include "PluginState.h"
#include "LockOn.h"
#include "Damage.h"
#include "Spot.h"
#include "EnemyCard.h"
#include "TakeCover.h"
#include "Select.h"
#include "Grab.h"
#include "Menu.h"
#include "World.h"

namespace Scintilla {
Ini ReadMainIni(std::istream& input) {
    Ini result;
    bool main = false;
    std::string line;
    const auto trim = [](std::string text) {
        const auto first = text.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return std::string{};
        return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
    };
    while (std::getline(input, line)) {
        if (line.starts_with("\xef\xbb\xbf")) line.erase(0, 3);
        const auto text = trim(line.substr(0, line.find_first_of(";#")));
        if (text.empty()) continue;
        if (text.front() == '[') { main = text == "[Main]"; continue; }
        const auto eq = text.find('=');
        if (!main || eq == text.npos) continue;
        const auto key = trim(text.substr(0, eq)), value = trim(text.substr(eq + 1));
        if (key.empty() || value.empty()) continue;
        char* end = nullptr;
        const long number = std::strtol(value.c_str(), &end, 10);
        if (end == value.c_str() + value.size()) result[key] = static_cast<int>(number);
    }
    return result;
}
}

namespace Scintilla::Plugin {
API* api = nullptr;
PrismaView g_view = 0;
bool domReady = false, session = false;
PluginOptions options;

bool ViewValid() { return api && g_view && api->IsValid(g_view); }

void Guard(const std::function<void()>& task) noexcept {
    try {
        task();
    } catch (const std::exception& e) {
        static int said = 0;
        if (said++ < 20) spdlog::error("{}", e.what());
    } catch (...) {}
}

Scintilla::Ini ReadIni(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return Scintilla::ReadMainIni(file);
}

void Later(std::function<void()> task) {
    if (const auto* tasks = F4SE::GetTaskInterface())
        tasks->AddTask([task = std::move(task)] { Guard(task); });
}

namespace {
constexpr const char* kBlockingMenus[] = {"MainMenu", "LoadingMenu", "FaderMenu", "PauseMenu", "Console", "PipboyMenu",
    "ContainerMenu", "BarterMenu", "TerminalMenu", "ExamineMenu", "LockpickingMenu", "LevelUpMenu",
    "SleepWaitMenu", "LooksMenu", "BookMenu", "SPECIALMenu", "CreditsMenu", "CookingMenu",
    "PowerArmorModMenu"};
}

void Configure() {
    LoadTuning();
    const auto defaults = ReadIni("Data/MCM/Config/WastelandInstinct/settings.ini");
    const auto changes = ReadIni("Data/MCM/Settings/WastelandInstinct.ini");
    ConfigureLockOn(defaults, changes);
    ConfigureDamage(defaults, changes);
    ConfigureSpots(defaults, changes);
    ConfigureEnemyCard(defaults, changes);
    ConfigureWorld(defaults, changes);
}

namespace {
void DomReady(PrismaView ready) noexcept {
    Guard([ready] {
        Later([ready] {
            if (ready != g_view || !ViewValid()) return;
            domReady = true;
            api->SetViewRole(g_view, PRISMA_UI_API::ViewRole::kWidget);
            api->Show(g_view);
            spdlog::info("Marker view ready");
        });
    });
}

void CreateView() {
    if (!api || ViewValid()) return;
    domReady = false;
    g_view = api->CreateView("WastelandInstinct/index.html", DomReady);
    if (!g_view) return;
    api->SetViewRole(g_view, PRISMA_UI_API::ViewRole::kWidget);
    api->Hide(g_view);
}

// Settings changed in MCM are read again when the pause menu closes.
class MenuWatch : public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event,
        RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override {
        if (!event.opening && std::string_view(event.menuName.c_str()) == "PauseMenu") Later(Configure);
        // Zones take their level as a place loads, so the log is told what they took once it has.
        if (!event.opening && (std::string_view(event.menuName.c_str()) == "LoadingMenu" ||
                std::string_view(event.menuName.c_str()) == "PauseMenu"))
            Later(WorldReport);
        // The pause menu over Wasteland's own takes the controls, so ours goes. Its changes are kept.
        if (event.opening && std::string_view(event.menuName.c_str()) == "PauseMenu") Later(CloseMenu);
        // No numbers or circles over a menu: the frame that would take them down does not run while the game is paused.
        if (event.opening && std::string_view(event.menuName.c_str()) == "ContainerMenu") GrabContainerMenu();
        if (event.opening)
            for (const auto* name : kBlockingMenus)
                if (std::string_view(event.menuName.c_str()) == name) {
                    Later(ClearCircles);
                    Later(RestorePick);
                    Later(ClearDamage);
                    Later(ClearSpots);
                    Later(ClearEnemyCard);
                    Later(EndInspect);
                }
        return RE::BSEventNotifyControl::kContinue;
    }
} menuWatch;
}

bool BlockingMenu() {
    const auto* ui = RE::UI::GetSingleton();
    if (!ui) return true;
    for (const auto* name : kBlockingMenus) if (ui->GetMenuOpen(RE::BSFixedString(name))) return true;
    return ViewValid() && api->IsAnyPanelVisible(g_view);
}

void HandleMessage(F4SE::MessagingInterface::Message* message) {
    if (!message) return;
    Guard([&] {
        using Messaging = F4SE::MessagingInterface;
        switch (message->type) {
        case Messaging::kPostLoad:
            api = PRISMA_UI_API::RequestPluginAPI<API>();
            if (!api) spdlog::warn("PrismaUI V12 unavailable: everything works, but no lock-on marker is drawn");
            break;
        case Messaging::kGameDataReady:
            if (!message->data) break;
            Later([] {
                static bool hooked = false;
                if (!hooked)
                    if (auto* ui = RE::UI::GetSingleton()) {
                        ui->RegisterSink<RE::MenuOpenCloseEvent>(&menuWatch);
                        hooked = true;
                    }
                InstallLockOn();
                InstallDamage();
                TakeCoverDataReady();
                Configure();
                CreateView();
            });
            break;
        case Messaging::kPreSaveGame:
            // Before it is written, not after: a gun lent to be looked over must not be saved as theirs.
            Guard([] { EndInspect(); });
            break;
        case Messaging::kPreLoadGame:
            Later([] { CloseMenu(); session = false; ResetLockOn(); });
            break;
        case Messaging::kPostLoadGame:
        case Messaging::kNewGame: {
            const bool newGame = message->type == Messaging::kNewGame;
            const bool success = newGame || message->data != nullptr;
            Later([success, newGame] {
                session = success;
                if (success) TakeCoverLoaded();
                Configure();
                if (success) WorldStarted(newGame);
                CreateView();
            });
            break;
        }
        default: break;
        }
    });
}
}

namespace {
bool F4SEAPI KeepMachine(RE::BSScript::IVirtualMachine* vm) {
    Scintilla::Plugin::KeepScriptMachine(vm);
    return true;
}
}

extern "C" __declspec(dllexport) constinit auto F4SEPlugin_Version = []() noexcept {
    F4SE::PluginVersionData version{};
    version.PluginVersion({0, 1, 0, 0});
    version.PluginName("WastelandInstinct");
    version.AuthorName("amicbail-cloud");
    version.UsesAddressLibrary(true);
    version.UsesSigScanning(false);
    version.HasNoStructUse(false);
    version.IsLayoutDependent(false);
    version.CompatibleVersions({F4SE::RUNTIME_1_11_240});
    version.MinimumRequiredXSEVersion({0, 7, 9, 0});
    return version;
}();

extern "C" __declspec(dllexport) bool F4SEAPI F4SEPlugin_Query(const F4SE::QueryInterface* f4se, F4SE::PluginInfo* info) {
    if (!f4se || !info) return false;
    info->infoVersion = F4SE::PluginInfo::kVersion;
    info->name = "WastelandInstinct";
    info->version = 1;
    return !f4se->IsEditor() && Scintilla::AE::RuntimeAllowed(f4se->RuntimeVersion());
}

extern "C" __declspec(dllexport) bool F4SEAPI F4SEPlugin_Load(const F4SE::LoadInterface* f4se) {
    if (!f4se || f4se->IsEditor()) return false;
    try {
        auto logger = spdlog::rotating_logger_mt("WastelandInstinct", "Data/F4SE/Plugins/WastelandInstinct.log",
            2 * 1024 * 1024, 2);
        logger->set_level(spdlog::level::debug);
        logger->flush_on(spdlog::level::debug);
        spdlog::set_default_logger(logger);
        if (!Scintilla::AE::RuntimeAllowed(f4se->RuntimeVersion())) {
            spdlog::error("unsupported runtime {}: needs 1.11.240; staying inert", f4se->RuntimeVersion().string());
            return false;
        }
        F4SE::Init(f4se, false);
        if (const auto* papyrus = F4SE::GetPapyrusInterface()) papyrus->Register(KeepMachine);
        if (!Scintilla::Plugin::RegisterMenuButton()) spdlog::warn("The MCM button could not be set up");
        Scintilla::Plugin::RegisterWorldSave();
        const auto* messaging = F4SE::GetMessagingInterface();
        if (!messaging || !messaging->RegisterListener(Scintilla::Plugin::HandleMessage)) return false;
        spdlog::info("Wasteland Instinct 0.1.0 for AE 1.11.240");
        return true;
    } catch (const std::exception& e) {
        OutputDebugStringA(e.what());
        return false;
    }
}
