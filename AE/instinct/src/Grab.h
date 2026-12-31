#pragma once

namespace RE {
class PlayerCharacter;
}

namespace Scintilla::Plugin {
// Picking loose things up by hand in third person. See GrabCore.h.
struct GrabOptions {
    bool enabled = true;
    bool needFreeHand = false;  // with both hands on a weapon nothing is looted
    double speed = 1.0;  // of the whole motion
    double bend = 1.0;   // of how far the back tips
    double reach = 1.0;         // how far off a thing can be, against the standard
};
void ConfigureGrab(const GrabOptions& chosen);
void InstallGrab();
void GrabStep(RE::PlayerCharacter& player, float delta, bool menu);  // once per player update
void ResetGrab();
bool Grabbing();
}
