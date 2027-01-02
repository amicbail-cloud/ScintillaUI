#pragma once
#include "Core.h"

namespace RE {
class PlayerCharacter;
}

namespace Scintilla::Plugin {
// A panel about the enemy locked on to, or under the crosshair. See EnemyCore.h.
void ConfigureEnemyCard(const Scintilla::Ini& defaults, const Scintilla::Ini& changes);
void EnemyCardStep(RE::PlayerCharacter& player, double dt, bool menu);  // once per player update
void ClearEnemyCard();                                                  // takes it down, as when a menu opens
void ResetEnemyCard();                                                  // and forgets what was watched
bool EnemyCardShowing();                                                // the overlay has to stay up while it is
}
