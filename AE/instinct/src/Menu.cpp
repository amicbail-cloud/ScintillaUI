#include "PluginState.h"
#include "Menu.h"
#include "MenuCore.h"
#include "TakeCover.h"
#include "TuningCore.h"
#include "RE/B/BSScriptUtil.h"
#include "Scaleform/G/GFx_FunctionHandler.h"
#include "Scaleform/G/GFx_Movie.h"
#include "Scaleform/G/GFx_Value.h"

// The button in MCM closes the pause menu and puts this page up with the game paused. Changes are held here while it is
// open; closing writes them to MCM's settings file (and tells MCM), and the figures for the hit chance to their own.
namespace Scintilla::Plugin {
namespace {
constexpr const char* kDefaults = "Data/MCM/Config/WastelandInstinct/settings.ini";
constexpr const char* kChanges = "Data/MCM/Settings/WastelandInstinct.ini";
constexpr const char* kFigures = "Data/F4SE/Plugins/WastelandInstinct_tuning.ini";

PrismaView menu = 0;
bool menuReady = false;
Scintilla::Menu::Flow flow;
int pageLines = 0;  // of the page's own messages, in the log
Scintilla::Ini changed;  // MCM settings changed in the menu and not yet written
bool retuned = false;

void WriteText(const std::filesystem::path& path, const std::string& text) {
    std::error_code ignored;
    std::filesystem::create_directories(path.parent_path(), ignored);
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << text;
    if (!file) spdlog::warn("Menu: could not write {}", path.string());
}

// MCM keeps its own copy of the settings, so it is told as well. The call runs once the game is no longer paused.
void TellMcm(const std::string& key, int value) {
    auto* machine = ScriptMachine();
    if (!machine || key.empty()) return;
    const RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> none;
    const RE::BSFixedString script{"MCM"}, mod{"WastelandInstinct"}, setting{(key + ":Main").c_str()};
    if (key.front() == 'b')
        machine->DispatchStaticCall(script, RE::BSFixedString{"SetModSettingBool"}, none, mod, setting, value != 0);
    else
        machine->DispatchStaticCall(script, RE::BSFixedString{"SetModSettingInt"}, none, mod, setting,
            static_cast<std::int32_t>(value));
}

void Commit() {
    if (!changed.empty()) {
        std::string text;
        if (std::ifstream file(kChanges, std::ios::binary); file)
            text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        WriteText(kChanges, Scintilla::Menu::MergeMain(text, changed));
        for (const auto& [key, value] : changed) TellMcm(key, value);
        spdlog::info("Menu: {} settings saved", changed.size());
    }
    if (retuned) {
        std::string text = "[Main]\r\n";
        EachTuning(tuning, [&](const char* name, int& value, int standard, int, int) {
            if (value != standard) text += std::format("{}={}\r\n", name, value);
        });
        WriteText(kFigures, text);
        spdlog::info("Menu: hit chance figures saved");
    }
    if (!changed.empty() || retuned) {
        changed.clear();
        retuned = false;
        Configure();
    }
}

// What the page needs to show: every setting as it stands, every figure, and a little about the character.
std::string State() {
    const auto defaults = ReadIni(kDefaults);
    auto now = defaults;
    for (const auto& [key, value] : ReadIni(kChanges))
        if (now.contains(key)) now[key] = value;
    std::string out = "{\"mod\":{";
    for (const auto& [key, value] : now) out += std::format("\"{}\":{},", key, value);
    if (out.back() == ',') out.pop_back();
    out += "},\"hit\":{";
    EachTuning(tuning, [&](const char* name, int& value, int, int, int) { out += std::format("\"{}\":{},", name, value); });
    out.pop_back();
    out += "},\"shot\":{";
    if (auto* player = RE::PlayerCharacter::GetSingleton()) {
        auto* values = RE::ActorValue::GetSingleton();
        const double perception = values && values->perception ? player->GetActorValue(*values->perception) : 5.0;
        out += std::format("\"level\":{},\"perception\":{}", std::clamp<int>(player->GetLevel(), 1, 50),
            std::clamp(static_cast<int>(perception), 1, 15));
    }
    return out + "}}";
}

double Now() { return static_cast<double>(GetTickCount64()) / 1000.0; }

void TakeControls() {
    const bool accepted = api->Focus(menu, true, false);  // and pause the game
    api->SetViewOwnsEscape(menu, true);
    spdlog::info("Menu: asked for the controls and a pause, {} (try {}, page has focus {}, pad bridge {})",
        accepted ? "accepted" : "refused", flow.tries + 1, api->HasFocus(menu),
        static_cast<int>(api->GetControllerActionBridgeState(menu)));
}

// What the page says to its own console, which is where its errors go.
void PageSays(PrismaView, PRISMA_UI_API::ConsoleMessageLevel level, const char* message) {
    if (message && pageLines < 30) {
        ++pageLines;
        spdlog::info("Menu: page ({}): {}", static_cast<int>(level), message);
    }
}

// A line saying what this is, then the values as an ini.
void Message(const char* argument, void*) {
    Guard([argument] {
        const std::string text = argument ? argument : "";
        if (text == "close") {
            spdlog::info("Menu: the page asked to close");
            CloseMenu();
            return;
        }
        const auto end = text.find('\n');
        if (text.starts_with("info\n")) {
            spdlog::info("Menu: page size {}", text.substr(end + 1));
            return;
        }
        if (end == std::string::npos || !flow.Up()) return;
        const auto what = text.substr(0, end);
        std::istringstream rest(text.substr(end + 1));
        const auto values = Scintilla::ReadMainIni(rest);
        if (what == "hit") {
            for (const auto& [name, value] : values) retuned = SetTuning(tuning, name, value) || retuned;
        } else if (what == "mod") {
            auto now = ReadIni(kDefaults);
            const auto known = now;
            for (const auto& [key, value] : ReadIni(kChanges)) now[key] = value;
            for (const auto& [key, value] : values) {
                if (!known.contains(key)) continue;
                if (now[key] != value || changed.contains(key)) changed[key] = value;
            }
        }
    });
}

void Ready(PrismaView ready) noexcept {
    Guard([ready] {
        api->DispatchToGameThread([](void* userdata) {
            Guard([userdata] {
                const auto view = static_cast<PrismaView>(reinterpret_cast<std::uintptr_t>(userdata));
                if (view != menu || !api->IsValid(menu)) return;
                api->BindGameThreadUIEvent(menu, "wiMenu", Message, nullptr);
                api->SetViewRole(menu, PRISMA_UI_API::ViewRole::kPanel);
                api->RegisterConsoleCallback(menu, PageSays);
                // While the page has focus these reach it as named actions and the game never sees the press.
                for (const char* button : {"A", "B", "X", "Y", "LB", "RB", "LT", "RT", "LS", "RS"})
                    if (!api->BindControllerAction(menu, button, button)) spdlog::warn("Menu: could not bind {}", button);
                menuReady = true;
                api->Hide(menu);  // MenuStep puts it up
            });
        }, reinterpret_cast<void*>(static_cast<std::uintptr_t>(ready)));
    });
}

void Open() {
    if (!api || !session || flow.Up()) return;
    api->CloseVanillaMenu("PauseMenu");  // MCM lives inside it
    flow.Open(Now());                    // MenuStep takes it from here, once the pause menu has gone
    spdlog::info("Menu: wanted");
    if (menu && api->IsValid(menu)) return;
    menuReady = false;
    menu = api->CreateView("WastelandInstinct/menu.html", Ready);
    if (menu) api->Hide(menu);
    else spdlog::warn("Menu: the page could not be made");
}

class OpenButton : public Scaleform::GFx::FunctionHandler {
public:
    void Call(const Params&) override {
        if (api) api->DispatchToGameThread([](void*) { Guard([] { Open(); }); }, nullptr);
    }
};

// F4SE hands every menu's script a place for plugin functions; ours is f4se.plugins.WastelandInstinct.OpenMenu.
bool F4SEAPI AddButton(Scaleform::GFx::Movie* movie, Scaleform::GFx::Value* plugin) {
    static auto* handler = new OpenButton();  // kept for the life of the game
    if (!movie || !plugin) return false;
    Scaleform::GFx::Value function;
    movie->CreateFunction(&function, handler);
    plugin->SetMember("OpenMenu", function);
    return true;
}
}

bool RegisterMenuButton() {
    const auto* scaleform = F4SE::GetScaleformInterface();
    return scaleform && scaleform->Register("WastelandInstinct", AddButton);
}

void LoadTuning() {
    tuning = Scintilla::Tuning{};
    for (const auto& [name, value] : ReadIni(kFigures)) SetTuning(tuning, name, value);
}

void MenuStep() {
    if (flow.state == Scintilla::Menu::Flow::State::Closed) return;
    const auto* ui = RE::UI::GetSingleton();
    if (!api || !ui) return;
    const bool there = menu && api->IsValid(menu);
    const bool pause = ui->GetMenuOpen(RE::BSFixedString{"PauseMenu"});
    const auto tries = flow.tries;
    const auto what = flow.Step(Now(), there && menuReady, pause, there && api->HasFocus(menu));
    if (flow.tries != tries) spdlog::warn("Menu: the controls were taken away");
    switch (what) {
    case Scintilla::Menu::Flow::Do::Show:
        api->Show(menu);
        api->InteropCall(menu, "wiMenuLoad", State().c_str());
        spdlog::info("Menu: on screen");
        break;
    case Scintilla::Menu::Flow::Do::Focus:
        TakeControls();
        break;
    case Scintilla::Menu::Flow::Do::Close:
        spdlog::warn("Menu: closed itself (pause menu open {}, page ready {}, tries {})", pause, menuReady, flow.tries);
        CloseMenu();
        break;
    case Scintilla::Menu::Flow::Do::Nothing: break;
    }
}

void CloseMenu() {
    if (flow.state == Scintilla::Menu::Flow::State::Closed) return;
    const bool up = flow.Up();
    flow.Close();
    if (api && menu && api->IsValid(menu)) {
        api->Unfocus(menu);
        api->Hide(menu);
    }
    if (up) {
        spdlog::info("Menu: closed");
        Commit();
    }
}
}
