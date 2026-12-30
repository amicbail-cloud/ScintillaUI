#pragma once
#include "Core.h"

namespace RE {
class PlayerCharacter;
}

namespace Scintilla::Plugin {
// A first try at taking cover: a tap of the lean button asks the game for its own cover action, and the navmesh the
// NPCs take cover from can be drawn on screen.
void ConfigureCoverTest(const Scintilla::Ini& defaults, const Scintilla::Ini& changes);
bool CoverTestOn();
bool InCover();
void CoverTap(RE::PlayerCharacter& player);                              // take cover, or leave it
void CoverTestStep(RE::PlayerCharacter& player, bool menu, bool holding, double stick);  // every frame
void DropCover();       // they can no longer be in cover
void ResetCoverTest();  // a game was loaded
bool CoverViewShowing();  // the view has something of ours on it
}
