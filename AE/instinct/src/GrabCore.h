#pragma once
// Picking a thing up by hand: which hand does it, how far off it can be, how the motion runs and how far the back has to
// bend. Plain maths, no game types. The idea follows the Skyrim mod Animated Interactions; the code is our own.
#include "PoseCore.h"
#include <numbers>

namespace Scintilla::Grab {
using Pose::Vec;

enum class Held { Nothing, OneHanded, TwoHanded };
enum class Hand { None, Left, Right };

struct WeaponTraits {
    bool drawn = false, gun = false, pistol = false, rifle = false, twoHandedMelee = false;
};

// Guns are told apart by their keywords, so a pistol given a stock counts as a rifle. A gun with neither is taken to
// need both hands. Fists, grenades and one handed blades leave a hand over.
inline Held HeldKind(const WeaponTraits& w) {
    if (!w.drawn) return Held::Nothing;
    if (w.gun) return w.pistol && !w.rifle ? Held::OneHanded : Held::TwoHanded;
    return w.twoHandedMelee ? Held::TwoHanded : Held::OneHanded;
}

// With nothing held, the hand on the item's side. With a weapon out, the left, the right keeping hold of it; unless the
// player wants a hand properly free first, and both are on the weapon.
inline Hand Choose(Held held, bool needFreeHand, double itemRightOfMiddle) {
    if (held == Held::Nothing) return itemRightOfMiddle > 6.0 ? Hand::Right : Hand::Left;
    if (held == Held::TwoHanded && needFreeHand) return Hand::None;
    return Hand::Left;
}

// In game units from the middle of the character and the soles of the feet.
inline constexpr double kReachFlat = 80.0, kReachUp = 170.0, kReachDown = 40.0;
inline constexpr double kFront = 1.9;   // radians either side of ahead
inline constexpr double kFloor = 45.0;  // lower than this is picked up crouching

inline bool Reachable(double flat, double height, double angle, double scale) {
    return flat <= kReachFlat * scale && height <= kReachUp && height >= -kReachDown && std::abs(angle) <= kFront;
}

inline constexpr double kCrouchTime = 0.3, kReachTime = 0.4, kGripTime = 0.12, kCarryTime = 0.45, kReturnTime = 0.3;

enum class Phase { Crouch, Reach, Grip, Carry, Return, Done };
struct At {
    Phase phase = Phase::Done;
    double arm = 0;     // 0 where the animation has it, 1 where we want it
    double travel = 0;  // 0 at the item, 1 at the hip
    double curl = 0;    // how closed the fingers are
};

inline double Ease(double u) {
    u = std::clamp(u, 0.0, 1.0);
    return u * u * (3 - 2 * u);
}

// The motion, `t` seconds in. The thing goes into the pack as the return starts.
inline At Timeline(double t, bool crouching) {
    if (crouching) {
        if (t < kCrouchTime) return {Phase::Crouch, 0, 0, 0};
        t -= kCrouchTime;
    }
    if (t < kReachTime) return {Phase::Reach, Ease(t / kReachTime), 0, 0.15};
    t -= kReachTime;
    if (t < kGripTime) return {Phase::Grip, 1, 0, 0.15 + 0.85 * Ease(t / kGripTime)};
    t -= kGripTime;
    if (t < kCarryTime) return {Phase::Carry, 1, Ease(t / kCarryTime), 1};
    t -= kCarryTime;
    if (t < kReturnTime) return {Phase::Return, 1 - Ease(t / kReturnTime), 1, 1 - Ease(t / kReturnTime)};
    return {Phase::Done, 0, 1, 0};
}

inline constexpr double kMostBend = 1.1;  // radians

// The bend over, worked out the way Animated Interactions does it: the back tips by the angle the thing sits below the
// chest, or leans back a little for something above it.
inline constexpr double kChest = 64.0, kCrouchedChest = 44.0;  // above the feet
inline constexpr double kMostOver = std::numbers::pi / 3, kMostBack = std::numbers::pi / 6;

inline double Lean(double flat, double height, double chest) {
    const double below = chest - height;
    const double angle = std::asin(std::min(1.0, std::abs(below) / std::max(flat, 1.0)));
    return below > 0 ? std::min(angle, kMostOver) : -std::min(angle, kMostBack);
}

// What the back does: that, or further over where the arm cannot otherwise reach.
inline double BackBend(double lean, double needed) { return needed > 0 ? std::max(lean, needed) : lean; }

// The least forward bend about `pivot`, towards the target, that brings the shoulder within `reach` of it; failing
// that, the bend that brings it nearest.
inline double Bend(Vec pivot, Vec shoulder, Vec target, double reach) {
    const double dx = target.x - pivot.x, dy = target.y - pivot.y;
    if (std::hypot(dx, dy) < 1e-3) return 0;
    const Vec axis = Pose::Right(std::atan2(dx, dy));
    double best = 0, nearest = Pose::Length(target - shoulder);
    for (int step = 0; step * 0.05 <= kMostBend + 1e-9; ++step) {
        const double angle = step * 0.05;
        const Vec moved = pivot + Pose::Apply(Pose::AboutAxis(axis, -angle), shoulder - pivot);
        const double distance = Pose::Length(target - moved);
        if (distance <= reach) return angle;
        if (distance < nearest - 1e-9) {
            nearest = distance;
            best = angle;
        }
    }
    return best;
}
}
