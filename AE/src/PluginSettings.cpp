#include "PluginState.h"

namespace Dosimeter::Plugin {
Dosimeter::Ini ReadIni(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return Dosimeter::ReadMainIni(file);
}
void SendSettings() {
    const auto defaults = ReadIni("Data/MCM/Config/DosimeterHUD/settings.ini");
    const auto overrides = ReadIni("Data/MCM/Settings/DosimeterHUD.ini");
    auto settings = Dosimeter::MakeSettings(defaults, overrides);
    {
        std::ifstream keybinds("Data/MCM/Settings/Keybinds.json", std::ios::binary);
        const auto key = keybinds ? Dosimeter::FindKeybind(keybinds, "DosimeterHUD", "PerkChoicesKey") : std::nullopt;
        Dosimeter::QuickLootFirst::Configure(Dosimeter::QuickLootFirstEnabled(defaults, overrides),
                                            key ? key->code : 0, key ? key->modifiers : 0);
    }
    dropMarkers = settings.value("legendaryDropMarkers", true);
    Dosimeter::Mines::SetEnabled(settings.value("mineWarnings", true));
    if (settings.contains("contextRules") && settings["contextRules"].is_object())
        dialogueRule = settings["contextRules"].value("dialogue", std::string("recommended"));
    Send(Json{{"settings", settings}, {"perkKey", Dosimeter::Mods::PerkMenuKey()}});
    maxEffectSeconds = 3600.0F * Dosimeter::EffectHourLimit(defaults, overrides);
    effectsKey.clear();
    settingsDirty = false;
    spdlog::info("MCM settings refreshed");
}
}
