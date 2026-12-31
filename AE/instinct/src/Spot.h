#pragma once
#include "Core.h"

namespace RE {
class PlayerCharacter;
}

namespace Scintilla::Plugin {
// The cover detector: draws what was found over the game, to check it finds the right places. See SpotCore.h.
void ConfigureSpots(const Scintilla::Ini& defaults, const Scintilla::Ini& changes);
void SpotStep(RE::PlayerCharacter& player, bool menu);  // once per player update
void ClearSpots();                                      // takes the drawing down, as when a menu opens
void ResetSpots();                                      // and forgets what was found
bool SpotsShowing();                                    // the overlay has to stay up while there are any
}
