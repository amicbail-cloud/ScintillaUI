#include "PluginState.h"
#include "TestTools.h"

namespace Scintilla::Plugin {
Scintilla::Ini ReadIni(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return Scintilla::ReadMainIni(file);
}
void SendSettings() {
    const auto defaults = ReadIni("Data/MCM/Config/ScintillaUI/settings.ini");
    const auto overrides = ReadIni("Data/MCM/Settings/ScintillaUI.ini");
    auto settings = Scintilla::MakeSettings(defaults, overrides);
    {
        std::ifstream keybinds("Data/MCM/Settings/Keybinds.json", std::ios::binary);
        const auto key = keybinds ? Scintilla::FindKeybind(keybinds, "ScintillaUI", "PerkChoicesKey") : std::nullopt;
        Scintilla::QuickLootFirst::Configure(Scintilla::QuickLootFirstEnabled(defaults, overrides),
                                            key ? key->code : 0, key ? key->modifiers : 0);
    }
    {
        std::ifstream keybinds("Data/MCM/Settings/Keybinds.json", std::ios::binary);
        const auto key = keybinds ? Scintilla::FindKeybind(keybinds, "ScintillaUI", "HideHudKey") : std::nullopt;
        hideHudKey = key ? key->code : 0;
        hideHudModifiers = key ? key->modifiers : 0;
        const Scintilla::Ini none;
        const auto& own = Scintilla::Setting(defaults, overrides, "bUseDefaults", 0, 1) ? none : overrides;
        // Off, then hold: D-pad down, left or up, left stick click, right stick click.
        constexpr unsigned kButtons[] = {0, 0x0002, 0x0004, 0x0001, 0x0040, 0x0080};
        hideHudPad = kButtons[std::clamp(Scintilla::Setting(defaults, own, "iHideHudButton", 1, 5), 0, 5)];
    }
    ConfigureTestTools(defaults, overrides);
    {
        // "Use the defaults" sets aside the player's own choices, as it does for the rest of the settings.
        const Scintilla::Ini none;
        const auto& own = Scintilla::Setting(defaults, overrides, "bUseDefaults", 0, 1) ? none : overrides;
        floatingPrompt = Scintilla::Setting(defaults, own, "bFloatingPrompt", 1, 1) != 0;
        damageNumbers = Scintilla::Setting(defaults, own, "bDamageNumbers", 1, 1) != 0;
        damageNumberSize = std::max(33, Scintilla::Setting(defaults, own, "iDamageNumberSize", 33, 200));
    }
    dropMarkers = settings.value("legendaryDropMarkers", true);
    dialogueBox = settings.value("dialogueBox", true);
    favouritesWheel = settings.value("favouritesWheel", true);
    favouritesSpeed = settings.value("favouritesSpeed", 25);
    favouritesList = settings.value("favouritesView", std::string("wheel")) == "list";
    questHideUnstarted = settings.value("questHideUnstarted", true);
    const auto effects = settings.value("fx", Json::object());
    nameEffects = effects.value("style", 1) == 1 && effects.value("weapons", std::string("dynamic")) != "off";
    packIcons = settings.value("fallUIIcons", true);
    transferMenu = settings.value("transferMenu", true);
    statCard = settings.value("hudProfile", std::string{}) == "diamondback";
    questPanel = settings.value("questPanel", true);
    favouritesRightOnly = settings.value("favouritesRightOnly", true);
    itemInfo = settings.value("itemInfo", true);
    Scintilla::Mines::SetEnabled(settings.value("mineWarnings", true));
    if (settings.contains("contextRules") && settings["contextRules"].is_object())
        dialogueRule = settings["contextRules"].value("dialogue", std::string("recommended"));
    Send(Json{{"settings", settings}, {"perkKey", Scintilla::Mods::PerkMenuKey()}});
    maxEffectSeconds = 3600.0F * Scintilla::EffectHourLimit(defaults, overrides);
    effectsKey.clear();
    settingsDirty = false;
    spdlog::info("MCM settings refreshed");
}
}
