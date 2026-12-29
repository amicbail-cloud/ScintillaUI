#pragma once

namespace RE {
class PlayerCharacter;
}

namespace Scintilla::Plugin {
// Leaning into turns and head tracking in third person. See PoseCore.h.
void ConfigurePose(bool lean, int headTracking);  // head: 0 off, 1 targeted, 2 curious
void InstallPose();
void PoseStep(RE::PlayerCharacter& player, float delta, bool menu);  // once per player update
void ResetPose();
double RiseHeight();  // how far the drawn hips are held below where the game has them, game units, negative
}
