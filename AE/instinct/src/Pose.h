#pragma once
#include <optional>

namespace RE {
class PlayerCharacter;
}

namespace Scintilla::Plugin {
// Leaning into turns and head tracking in third person. See PoseCore.h.
void ConfigurePose(bool lean, int headTracking);  // head: 0 off, 1 targeted, 2 curious
void InstallPose();
void PoseStep(RE::PlayerCharacter& player, float delta, bool menu);  // once per player update
void ResetPose();
// How the animation holds the chest, for putting their back to a wall: its turn from their heading, and where it is
// ahead of and across from the point they stand on.
struct Torso { double yaw = 0, ahead = 0, across = 0; };
std::optional<Torso> PlayerTorso();
}
