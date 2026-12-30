#pragma once

namespace RE {
class PlayerCharacter;
}

namespace Scintilla::Plugin {
// Leaning into turns, head tracking and a hand on nearby walls in third person. See PoseCore.h and TouchCore.h.
void ConfigurePose(bool lean, int headTracking, bool wallTouch);  // head: 0 off, 1 targeted, 2 curious
void InstallPose();
void PoseStep(RE::PlayerCharacter& player, float delta, bool menu);  // once per player update
void ResetPose();
}
