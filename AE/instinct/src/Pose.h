#pragma once
#include "PoseCore.h"
#include <array>
#include <optional>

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

// A hand reaching for something and bringing it back. The back bends and twists to suit.
struct TakePose {
    double arm = 0;            // 0 where the animation has the arm, 1 where this puts it
    int side = -1;             // -1 left, 1 right
    double x = 0, y = 0, z = 0;  // what the hand is bound for, in the world
    double travel = 0;         // 0 reaching out, 1 at the hip
    double twist = 0;          // of the upper body towards it, radians clockwise
    double lean = 0;           // of the back over towards it, radians
    double toward = 0;         // the way the thing lies, a world heading
    double curl = 0;           // how closed the fingers are
    double under = 3;          // how far the thing's middle stands off the palm
    Scintilla::Pose::Vec fingers{0, 1, 0}, palm{0, 0, -1};  // how the hand lies as it takes hold
};
void SetTakePose(const TakePose& pose);
// Which way round the engine stores rotations, once the player's own bones have told.
bool RotationsTransposed();
// Whether the shapes of the body and gun are wanted for drawing.
void ConfigureBody(bool show);
void NoteCoverPose();  // write down, shortly, how the cover animation has them
std::pair<float, float> CoverPress();  // how far the figure is drawn to the wall, east and north
std::optional<double> CoverChest();  // in cover, which way the chest is turned from the heading, right positive
// Where that hand has got to, for what it carries.
// A gun they hold to be looked over, turned in their hands from where the animation has it.
struct GunPose {
    double blend = 0;           // 0 as the animation has it, 1 turned and raised as asked
    double roll = 0, tip = 0;   // over about the barrel, and the muzzle up
    bool pistol = false;        // held up further, having one hand under it
};
void SetGunPose(const GunPose& pose);
// About where the middle of the held gun is, in the world.
std::optional<Scintilla::Pose::Vec> HeldGunSpot();

struct HandSpot {
    bool known = false;
    Scintilla::Pose::Vec wrist, fingers, palm;
};
HandSpot TakingHand();
// The most that has been asked of the arm doing a pickup since this was last called. Radians, and reach as a share of
// the arm's length.
struct ArmReport { double reach = 0, wrist = 0, twist = 0, jump = 0; };
ArmReport TakeArmReport();
}
