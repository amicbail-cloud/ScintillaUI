#pragma once
#include "Core.h"
#include <string>

namespace RE {
class PlayerCharacter;
}

namespace Scintilla::Plugin {
// Testing cover: its menu switches, a line of text saying what it did, and the navmesh cover edges drawn on screen.
void ConfigureCoverTest(const Scintilla::Ini& defaults, const Scintilla::Ini& changes);
bool CoverTestOn();
void CoverSay(std::string text);
void CoverTestStep(RE::PlayerCharacter& player, bool menu);  // every frame
void ResetCoverTest();  // a game was loaded
bool CoverViewShowing();  // the view has something of ours on it
}
