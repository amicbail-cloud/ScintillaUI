#pragma once
#include "PluginState.h"

// Scoped guns in third person. The game swaps to first person to show a scope; while this is on, the gun held is told
// it has none, and D-pad up while aiming gives it the scope back until the aim is let go.
namespace Scintilla::Plugin {
void ConfigureScope(bool stayInThirdPerson);
void ScopeStep(RE::PlayerCharacter& player, double dt, bool menu);
bool ScopedAim();  // aiming a scoped gun in third person, when D-pad up is the scope's
void ResetScope();
}
namespace Scintilla::Scope {
// Whether these flags are a scoped gun's, even while the scope is being held back.
bool Scoped(const RE::TESObjectWEAP::InstanceData& data);
}
