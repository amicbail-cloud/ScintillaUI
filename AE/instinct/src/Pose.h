#pragma once

namespace RE {
class PlayerCharacter;
}

namespace Scintilla::Plugin {
// Leaning into turns and on slopes, head tracking and hands on nearby walls in third person. See PoseCore.h and TouchCore.h.
// head: 0 off, 1 targeted, 2 curious.
void ConfigurePose(bool lean, int headTracking, bool wallTouch, bool slopeLean, bool wallBrace);
void InstallPose();
void PoseStep(RE::PlayerCharacter& player, float delta, bool menu);  // once per player update
void ResetPose();
}
