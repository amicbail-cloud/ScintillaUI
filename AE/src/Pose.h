#pragma once

namespace RE {
class PlayerCharacter;
}

namespace Scintilla::Plugin {
// Leaning into turns and head tracking in third person. See PoseCore.h.
void ConfigurePose(bool lean, bool headTracking);
void InstallPose();
void PoseStep(RE::PlayerCharacter& player, float delta, bool menu);  // once per player update
void ResetPose();
}
