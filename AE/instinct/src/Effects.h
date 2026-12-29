#pragma once
#include "PluginState.h"
#include "PerkCore.h"

// The game's own perks, carried into the lock: reading what the player holds and has, and bringing about knockdown,
// disarm, cripple and stagger on a shot that lands after the aim has been held on one part.
namespace Scintilla::Plugin {
struct PerkState {
    Scintilla::Perks::Weapon weapon;
    Scintilla::Perks::Ranks ranks;
    std::uint32_t weaponID = 0;
};
PerkState ReadPerks(RE::PlayerCharacter& player);
void InstallEffects();
// While these are offered, a shot from that weapon landing on that part of that target rolls each chance.
void ArmEffects(std::uint32_t target, std::uint32_t weapon, Scintilla::Perks::Part part,
    const std::array<int, Scintilla::Perks::kEffects>& chances);
void EffectsStep(double dt);
void ResetEffects();
}
