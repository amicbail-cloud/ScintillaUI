#pragma once

namespace RE {
class PlayerCharacter;
}

namespace Scintilla::Plugin {
// Moving in any direction with a weapon out in third person, while the camera orbits freely. See MoveCore.h.
// `feel`: 0 the game's own, 1 natural, 2 quick, 3 heavy.
struct MovementOptions {
    bool enabled = true;
    int turnSpeed = 100;       // percent
    bool cameraFollows = true;
    int feel = 1;
    bool feelAway = true;      // the feel with the weapon put away too
    int carryWeight = 100;     // how much what they carry slows them, percent; 0 for not at all
    bool easeTurns = true;     // sharp turns slow the run
};
void ConfigureMovement(const MovementOptions& chosen);
double MovementLean();  // how much the chosen feel leans, 1 being usual
void InstallMovement();
// Around the player's own update each frame. `locked` is the lock-on in use.
void MovementBefore(RE::PlayerCharacter& player, float delta, bool locked, bool menu);
void MovementAfter();
void ResetMovement();
void FaceView(RE::PlayerCharacter& player);  // turns the character the way the camera looks, the view kept
bool MovingFreely();     // the camera orbits and the character faces where they run
bool FeelOnFoot();       // weapon away, third person, and the chosen feel is wanted then too
bool FacingForAction();  // aiming, locked or attacking with a weapon out
}
