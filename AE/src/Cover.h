#pragma once

namespace RE {
class PlayerCharacter;
}

namespace Scintilla::Plugin {
// Leaning round corners in third person. See CoverCore.h.
struct CoverLean {
    int side = 1;        // -1 left, +1 right
    double blend = 0;    // 0 upright to 1 leaned out
    double offset = 0;   // sideways, game units, right positive
};
void ConfigureCover(bool enabled);
void CoverStep(RE::PlayerCharacter& player, float delta, bool menu);  // once per player update
CoverLean CurrentLean();
void ShiftBody();  // after the camera update each frame: moves and tilts the drawn character
void ResetCover();
}
