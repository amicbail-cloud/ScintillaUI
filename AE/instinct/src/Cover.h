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
void PulseFire(bool on, bool firing = false);  // a held trigger is given to the game as one pull after another, for single shots
void ShotGone();          // one has left the gun: let go, and pull again
void Tap(unsigned buttons);  // pressed for the game for a moment
// Buttons the game is not to see, and with them the sticks and triggers. Nothing and false gives it all back.
void HoldBack(unsigned buttons, bool sticks);
}
