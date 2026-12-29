#pragma once
#include "PluginState.h"
#include "PerkCore.h"
#include <RE/T/TESConditionItem.h>

// The game's own perks, carried into the lock: reading what the player holds and has, and making the game's own
// knockdown, disarm, cripple and stagger rolls likelier while the aim is held on one part. No roll of our own.
namespace Scintilla::Plugin {
struct PerkState {
    Scintilla::Perks::Weapon weapon;
    Scintilla::Perks::Ranks ranks;
};
PerkState ReadPerks(RE::PlayerCharacter& player);
void InstallEffects();
// Raises the rolls behind the effects wanted (those above 0) and puts every other one back. Lasts a second, so a shot
// still in the air counts. Says which effects were in fact raised.
std::array<bool, Scintilla::Perks::kEffects> ArmEffects(const std::array<int, Scintilla::Perks::kEffects>& wanted, const Scintilla::Perks::Weapon& weapon,
    const Scintilla::Perks::Ranks& ranks);
void EffectsStep(double dt);
void ResetEffects();
}
