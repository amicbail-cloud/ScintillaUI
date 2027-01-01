#pragma once
#include <string_view>

// What the plugin reads straight from the controller and the equipped weapon.
#include "GrabCore.h"

namespace Scintilla::Live {
struct PadAim { double x = 0, y = 0; unsigned buttons = 0; bool aim = false, attack = false; double lx = 0, ly = 0; bool trigger = false; };  // trigger: LT itself
void SetAimHeld(bool on);  // the plugin is aiming for the player, as if the left trigger were held
PadAim ReadPadAim();  // the sticks and the buttons held, straight from the controller
PadAim ReadPadRaw();  // the same while the rest of the mod is being told nothing
void SetPadAway(bool on);  // while something else has the controller, ReadPadAim reads as untouched
std::string_view WeaponType();  // the kind of gun held, or "melee"
Scintilla::Grab::WeaponTraits HeldTraits();  // what the weapon in hand asks of the hands
bool HeldThrowsSlowly();  // plasma and launchers, whose shots are slow enough to be worth leading
std::string_view WeaponClass();  // the same with a scope left out of it, as perks and sweet spots see it
struct NativeHudSnapshot { bool hidden = false; };
NativeHudSnapshot LatestNativeHud();  // whether the game's own HUD is put away
}
