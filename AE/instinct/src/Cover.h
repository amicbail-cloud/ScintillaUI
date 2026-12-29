#pragma once

namespace RE {
class PlayerCharacter;
}

namespace Scintilla::Plugin {
// Lean mode in third person. See CoverCore.h.
struct CoverLean {
    int side = 1;        // -1 left, +1 right
    double blend = 0;    // how far the camera has gone over to that side, 0 to 1
    double offset = 0;   // sideways, game units, right positive
    double lift = 0;  // how far the camera moves with the character, down being negative
    double rise = 0;  // how far out of the crouch is asked for, 0 to 1
    bool up = false;  // the game has them standing for it
};
void ConfigureCover(bool enabled);
void CoverStep(RE::PlayerCharacter& player, float delta, bool menu, bool held);  // once per player update
bool Anchored();
bool StickHeldBack();  // the game is not being shown the left stick while anchored
bool LeanEnabled();
CoverLean CurrentLean();
void ShiftBody();  // after the camera update each frame: moves and tilts the drawn character
void ResetCover();
void BlinkAim(bool on);  // the game is told the aim is let go, for a moment
}
