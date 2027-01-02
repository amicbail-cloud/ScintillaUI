#pragma once
#include <cstdint>
#include <optional>
#include "Core.h"

namespace RE {
class NiPoint3;
class PlayerCharacter;
class TESObjectREFR;
}

namespace Scintilla::Plugin {
void ConfigureLockOn(const Scintilla::Ini& defaults, const Scintilla::Ini& changes);
void InstallLockOn();
void ResetLockOn();
bool HoldingGun(RE::PlayerCharacter& player);
bool MarkerShowing();
std::uint32_t LockedTarget();  // the form id of who is locked on to, or 0
  // the player hit someone; safe on any thread
// A clear line to a thing, past people and invisible volumes.
// Distance to something solid and not alive, for a hand to rest on.
std::optional<double> SurfaceBeside(RE::PlayerCharacter& player, const RE::NiPoint3& from, const RE::NiPoint3& to);
bool CanSee(RE::PlayerCharacter& player, RE::TESObjectREFR& target, const RE::NiPoint3& from, const RE::NiPoint3& to);
// How far along the line the first wall is, game units; nothing if the whole line is clear. People do not count.
bool AutomaticGun(RE::PlayerCharacter& player);  // holds the trigger to keep firing
std::optional<double> WallDistance(RE::PlayerCharacter& player, const RE::NiPoint3& from, const RE::NiPoint3& to);
}
