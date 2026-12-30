#pragma once
#include "PluginState.h"
#include "AccuracyCore.h"
#include "PerkCore.h"
#include <RE/T/TESObjectWEAP.h>

// What is going on around a shot, read from the game for the hit chance. Nothing here changes anything, except that
// holding breath spends action points.
namespace Scintilla::Plugin {
// The gun's own figures beyond its spread: its scope, its barrel and its kick.
struct GunFacts {
    bool scoped = false;
    double scope = 0;   // magnification; 0 without a scope
    double barrel = 1;  // range figure against the plain gun's
    double recoil = 1;  // kick against the plain gun's
};
GunFacts ReadGunFacts(const RE::TESObjectWEAP& weapon, const RE::TESObjectWEAP::InstanceData* instance,
    const RE::BGSAimModel::Data* aim, bool scopeKeyword);
bool ScopedGun(RE::PlayerCharacter& player);

Scintilla::Accuracy::TargetState ReadTargetState(RE::PlayerCharacter& player, RE::Actor& target, double targetSpeed);
double CreatureSize(const RE::Actor& target);
// The part aimed at against the torso, by the creature's own figures; `part` is a body part type, -1 for the torso.
double PartOdds(const RE::Actor& target, int part);
int CrippledArms(RE::PlayerCharacter& player);
bool Mentats(RE::PlayerCharacter& player);

// How close the walls are on both sides, 0 to 1, smoothed. Call every frame.
double TightSpace(RE::PlayerCharacter& player, double dt);
// Whether part, but not necessarily all, of the target is hidden from the character's head.
bool BehindCover(RE::PlayerCharacter& player, RE::Actor& target, const RE::NiPoint3& torso, double dt);

// Holding breath: the button held for a moment with a scoped gun up. Spends action points while it lasts.
bool BreathStep(RE::PlayerCharacter& player, bool able, bool down, bool sniper, double dt);
inline constexpr double kBreathAfter = 0.35;  // seconds held before it counts; a shorter press is a tap

void ResetSituation();
}
