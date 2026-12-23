#include "PluginState.h"
#include <cmath>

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
}

void SlowTimeTick() {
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
