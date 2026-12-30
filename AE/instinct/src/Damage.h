#pragma once
#include "Core.h"

namespace Scintilla::Plugin {
// Floating damage numbers over whoever the player hits.
void InstallDamage();
void ConfigureDamage(const Scintilla::Ini& defaults, const Scintilla::Ini& changes);
void DamageStep();        // every frame: puts the view away once the last number has gone
void ClearDamage();       // takes every number down at once
bool DamageShowing();
}
