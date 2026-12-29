#pragma once
#include "Core.h"
#include <optional>

namespace RE {
class NiPoint3;
class PlayerCharacter;
class TESObjectREFR;
}

namespace Scintilla::Plugin {
void ConfigureLockOn(const Scintilla::Ini& defaults, const Scintilla::Ini& changes);
void InstallLockOn();
void ResetLockOn();
// How far along the line (0..1) scenery is, or nothing if it is clear. People are passed through.
std::optional<double> Obstacle(RE::PlayerCharacter& player, const RE::NiPoint3& from, const RE::NiPoint3& to);
// A clear line to a thing, past people and invisible volumes.
bool CanSee(RE::PlayerCharacter& player, RE::TESObjectREFR& target, const RE::NiPoint3& from, const RE::NiPoint3& to);
}
