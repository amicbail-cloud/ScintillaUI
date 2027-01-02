#pragma once
#include "Core.h"

namespace Scintilla::Plugin {
// One World: each encounter zone held at a level rolled once for the character, and the main quest on a rising ladder.
void RegisterWorldSave();  // keeps each character's world in the co-save; on plugin load
void ConfigureWorld(const Scintilla::Ini& defaults, const Scintilla::Ini& changes);
void WorldStarted(bool newGame);  // a game loaded or begun
void WorldReport();               // writes the levels the game is holding to the log
}
