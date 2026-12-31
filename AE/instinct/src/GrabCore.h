#pragma once
// Picking a thing up by hand: which hand does it, how far off it can be, how the motion runs and how far the back
// bends. Plain maths, no game types. The idea follows the Skyrim mod Animated Interactions; the code is our own.
#include "TouchCore.h"
#include <array>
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
inline constexpr double kPickFlat = 115.0,  // past an arm's length the thing is drawn to the hand
     kPickFloor = 70.0,  // on the floor there is nothing in the way of stepping closer
     kReachUp = 170.0, kReachDown = 40.0;
inline constexpr double kFront = 1.9;   // radians either side of ahead
inline constexpr double kFloor = 28.0;  // lower than this, shin height and under, is picked up crouching

inline double PickReach(double height, double scale) { return (height < kFloor ? kPickFloor : kPickFlat) * scale; }

inline bool Reachable(double flat, double height, double angle, double scale) {
    return flat <= PickReach(height, scale) && height <= kReachUp && height >= -kReachDown && std::abs(angle) <= kFront;
}

inline constexpr double kCrouchTime = 0.55, kReachTime = 0.8, kGripTime = 0.2, kCarryTime = 0.75, kReturnTime = 0.45;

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

// How far the thing has come to the hand, 0 to 1: it starts when the arm is half way out and is in the palm as the
// fingers close. Close to, that is a nudge; past the arm's reach, it slides.
inline double Pull(double t, bool crouching) {
    const double reach = crouching ? kCrouchTime : 0.0;
    const double from = reach + kReachTime * 0.5, to = reach + kReachTime + kGripTime;
    return Ease(std::clamp((t - from) / (to - from), 0.0, 1.0));
}

// How a thing sits in the hand. A palm that is not quite level tips what lands on it: this is the turn, in the world,
// from level to flat on the palm, `share` of the way. Never more than a radian.
inline Pose::Mat Settle(Vec palm, double share) {
    const Vec up{0, 0, 1}, axis = Pose::Cross(up, palm);
    const double size = Pose::Length(axis);
    if (size < 1e-6) return Pose::Identity();
    const double angle = std::min(1.0, std::atan2(size, Pose::Dot(up, palm)));
    return Pose::AboutAxis(axis * (1.0 / size), angle * std::clamp(share, 0.0, 1.0));
}

// Where a thing was in the hand as the fingers closed on it. From then on it goes where the hand goes and turns as
// the hand turns.
struct Anchor {
    Pose::HandWays ways;
    Vec offset;      // of its middle from the wrist
    Pose::Mat turn;  // how it had been turned from the way it lay
};
struct InPalm {
    Vec middle;
    Pose::Mat turn;
};
inline InPalm HeldAt(const Anchor& anchor, Vec wrist, const Pose::HandWays& now) {
    const Pose::Mat moved = Pose::Between(anchor.ways, now);
    return {wrist + Pose::Apply(moved, anchor.offset), Pose::Multiply(moved, anchor.turn)};
}

// The hand is read a frame after it was posed: carry it on by what it moved last, so the thing does not trail.
inline Vec Ahead(Vec now, Vec before, double most) {
    const Vec step = now - before;
    const double length = Pose::Length(step);
    return now + (length > most ? step * (most / length) : step);
}

// Item attract: no reaching, the thing flies to the body, gathering speed, and is gone.
inline double AttractTime(double distance) { return std::clamp(0.2 + distance / 600.0, 0.25, 0.6); }
inline Vec AttractAt(Vec from, Vec body, double share) {
    share = std::clamp(share, 0.0, 1.0);
    Vec at = from + (body - from) * (share * share);
    at.z += std::sin(share * std::numbers::pi) * 8.0;
    return at;
}

// How far the back tips, in radians, by how high the thing is above the feet and nothing else: it is never folded
// further to make up distance. Straight lines between the heights, so there is no jump from one angle to the next.
struct Mark {
    double height, degrees;
};
inline constexpr std::array<Mark, 3> kStanding{{{38, 40}, {56, 25}, {85, 0}}};  // knee, hip, chest
inline constexpr std::array<Mark, 2> kCrouched{{{28, 5}, {55, 0}}};             // the crouch does all but a nod of it

template <std::size_t N>
double Along(const std::array<Mark, N>& marks, double height) {
    double degrees = marks.front().degrees;
    for (std::size_t i = 1; i < N; ++i)
        if (height > marks[i - 1].height) {
            const auto& a = marks[i - 1];
            const auto& b = marks[i];
            degrees = a.degrees + (b.degrees - a.degrees) * std::min(1.0, (height - a.height) / (b.height - a.height));
        }
    return degrees;
}

inline double BendFor(double height, bool crouched) {
    return (crouched ? Along(kCrouched, height) : Along(kStanding, height)) * std::numbers::pi / 180.0;
}
}
