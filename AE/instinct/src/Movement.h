#pragma once

namespace RE {
class PlayerCharacter;
}

namespace Scintilla::Plugin {
// Moving in any direction with a weapon out in third person, while the camera orbits freely. See MoveCore.h.
void ConfigureMovement(bool enabled, int turnSpeedPercent, bool cameraFollows);
void InstallMovement();
// Around the player's own update each frame. `locked` is the lock-on in use.
void MovementBefore(RE::PlayerCharacter& player, float delta, bool locked, bool menu);
void MovementAfter();
void ResetMovement();
bool MovingFreely();     // the camera orbits and the character faces where they run
bool FacingForAction();  // aiming, locked or attacking with a weapon out
}
