#pragma once
#include <string>
#include "Core.h"

// The transfer menu that stands in for the game's container menu. The game's menu stays open underneath
// (see-through), so items are moved and the 3D item is shown by the game itself.
namespace Scintilla::Transfer {
struct State {
    bool open = false;      // the container menu is up and ours may stand in for it
    bool message = false;   // a game message box is up over it: hand the controls back until it is answered
    Json data;              // what the view draws
};
struct Placement { int across = 26; int drop = 36; int scale = 45; bool centre = true; };

// Both run on the game's UI thread only.
State Read(const Placement& place);
void Act(const Json& action);
// Set once at load: the 1.10.984 build stores stack numbers two bytes wide.
void UseWideStackIndices(bool wide);
}
