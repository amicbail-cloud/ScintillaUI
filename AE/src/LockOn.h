#pragma once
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
// A clear line to a thing, past people and invisible volumes.
bool CanSee(RE::PlayerCharacter& player, RE::TESObjectREFR& target, const RE::NiPoint3& from, const RE::NiPoint3& to);
}
