#include "PluginState.h"
#include <cmath>
#include <map>
#include <string>

// Slows the game while the favourites wheel is up, and gives the speed back when it closes.
namespace Scintilla::Plugin {
namespace {
float Speed() {
#if defined(SCINTILLA_AE)
    return RE::BSTimer::QGlobalTimeMultiplier();
#else
    static REL::Relocation<float*> value{ REL::RelocationID(365546, 2666307) };
    return *value;
#endif
}
void SetSpeed(float multiplier) {
#if defined(SCINTILLA_AE)
    if (auto* timer = RE::BSTimer::GetSingleton()) timer->SetGlobalTimeMultiplier(multiplier, true);
#else
    static REL::Relocation<void*> timer{ REL::RelocationID(1256126, 2703179) };
    using Fn = void (*)(void*, float, bool);
    static REL::Relocation<Fn> set{ REL::RelocationID(1419977, 2267970) };
    set(reinterpret_cast<void*>(timer.address()), multiplier, true);
#endif
}

// On a controller the game opens favourites from any D-pad direction. Unbinding up, down and left in the
// gameplay control map leaves only right; turning the setting off puts the bindings back.
// The dialogue menu (XDI) reads those same events to move through its list, so they are also put back for
// as long as it is open. XDI itself stops favourites from opening there.
void FavouriteButtonsTick() {
    static std::map<std::string, std::int32_t> removed;
    static bool listed = false;
    auto* controls = RE::ControlMap::GetSingleton();
    if (!controls) return;
    auto* context = controls->controlMaps[std::to_underlying(RE::UserEvents::INPUT_CONTEXT_ID::kMainGameplay)];
    if (!context) return;
    auto& mappings = context->deviceMappings[std::to_underlying(RE::INPUT_DEVICE::kGamepad)];
    if (mappings.empty()) return;
    const auto* ui = RE::UI::GetSingleton();
    const bool talking = ui && ui->GetMenuOpen(RE::BSFixedString("DialogueMenu"));
    const bool rightOnly = favouritesRightOnly && !talking;
    // The D-pad direction that hides the HUD is that button's alone.
    const auto hides = talking || hideHudPad > 0x4 ? 0 : static_cast<std::int32_t>(hideHudPad);
    const auto taken = [&](std::int32_t key) {
        return (rightOnly && (key == 0x1 || key == 0x2 || key == 0x4)) || (hides && key == hides);
    };
    for (auto& mapping : mappings) {
        const std::string name = mapping.eventID.c_str();
        const auto key = mapping.inputKey;
        if (!listed && (key == 0x1 || key == 0x2 || key == 0x4 || key == 0x8))
            spdlog::info("Favourites: D-pad 0x{:X} is bound to '{}'", key, name);
        const bool favourite = _strnicmp(name.c_str(), "Quickkey", 8) == 0 || _strnicmp(name.c_str(), "Favorite", 8) == 0;
        if (!favourite) continue;
        if (taken(key)) {
            removed[name] = key;
            mapping.inputKey = RE::ControlMap::kInvalid;
        } else if (key == static_cast<std::int32_t>(RE::ControlMap::kInvalid)) {
            if (const auto found = removed.find(name); found != removed.end() && !taken(found->second))
                mapping.inputKey = found->second;
        }
    }
    listed = true;
}
}

void SlowTimeTick() {
    FavouriteButtonsTick();
    static float applied = 0.0F;   // what we set, or 0 while the game runs at its own speed
    const auto* ui = RE::UI::GetSingleton();
    const bool want = session && options.live && favouritesSpeed < 100 && ui && ui->GetMenuOpen(RE::BSFixedString("FavoritesMenu"));
    if (want && applied == 0.0F) {
        // Jet, VATS and the like own the speed while they run: only slow a game that is at its normal pace.
        if (std::abs(Speed() - 1.0F) > 0.01F) return;
        applied = static_cast<float>(favouritesSpeed) / 100.0F;
        SetSpeed(applied);
        spdlog::info("Favourites: game speed {}%", favouritesSpeed);
    } else if (!want && applied != 0.0F) {
        // If something else has changed the speed since, it is theirs now.
        if (std::abs(Speed() - applied) <= 0.01F) SetSpeed(1.0F);
        applied = 0.0F;
        spdlog::info("Favourites: game speed restored");
    }
}
}
