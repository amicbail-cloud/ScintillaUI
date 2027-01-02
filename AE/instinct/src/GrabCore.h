#pragma once
// Picking a thing up by hand: which hand does it, how far off it can be, how the motion runs and how far the back
// bends. Plain maths, no game types. The idea follows the Skyrim mod Animated Interactions; the code is our own.
#include "TouchCore.h"
#include <algorithm>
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

// The way the hand takes hold, from where it has to reach: down on the top of what is well below the shoulder, round
// the side of what is about level with it, and from in front, palm away from the body, at what is above.
struct Grip {
    Vec fingers, palm;
};
inline Grip GripFor(Vec shoulder, Vec thing, Vec forward, Vec outward, bool flat_thing = false) {
    const Vec up{0, 0, 1}, down{0, 0, -1};
    const Vec to = thing - shoulder, flat = Pose::Flat(to, up);
    const Vec toward = Pose::Unit(flat, forward);
    const double rise = std::atan2(to.z, Pose::Length(flat));  // below the shoulder is less than nothing
    const double high = Ease((rise - 0.15) / 0.5);
    // A thing lying flat is taken from above unless it is up over the shoulder.
    const double top = std::max(Ease((-rise - 0.25) / 0.55), flat_thing ? 1.0 - high : 0.0);
    const double side = std::max(0.0, 1.0 - top - high);
    const Vec inward = Pose::Unit(Pose::Flat(outward * -1.0, toward), outward * -1.0);
    const Vec fingers = Pose::Unit(toward * (1.0 - 0.7 * high) + up * (high - 0.35 * top - 0.1 * side), toward);
    const Vec palm = Pose::Unit(Pose::Flat(down * top + inward * side + toward * high, fingers), down);
    return {fingers, palm};
}
// Flat: much wider than it is tall, and not tall in itself. Sizes are half the thing's height and widths as it lies.
inline bool LiesFlat(double halfUp, double halfAcross, double halfAlong) {
    return halfUp <= 5.0 && halfUp <= 0.4 * std::max(halfAcross, halfAlong);
}

// Carried to the hip the hand comes round to hang as a hand does, palm to the body.
inline Grip Carried(const Grip& took, double travel, Vec forward, Vec outward) {
    const Vec hang = Pose::Unit(forward - Vec{0, 0, 0.15});
    const Vec fingers = Pose::Unit(took.fingers * (1.0 - travel) + hang * travel, forward);
    const Vec palm = Pose::Unit(Pose::Flat(took.palm * (1.0 - travel) - outward * travel, fingers), took.palm);
    return {fingers, palm};
}

// Containers and bodies are not picked up: the hand goes on them as things are taken out.
inline constexpr double kRestFlat = 80.0,  // further off than this and no hand could be laid on it
    kRestCrouch = 40.0;                     // a place lower than this is crouched to
inline constexpr double kRestSlack = 10.0;  // once offered, it is not lost by drawing back this little

// Near enough for the loot list: where a hand could be laid on it, from the feet. A reach set longer does not carry
// the list further than the hand goes.
inline bool LootReach(double flat, double height, double scale, bool offered) {
    return flat <= kRestFlat * std::min(scale, 1.0) + (offered ? kRestSlack : 0.0) && height <= 190.0 && height >= -90.0;
}

struct Touch {
    Vec at, normal;
};
// Where the hand goes on a box, both given in the box's own frame: on top if the top is below `from`, else on the face
// towards it, a little in from the edges.
inline Touch OnBox(Vec from, Vec low, Vec high, double inset) {
    const auto in = [&](double v, double a, double b) {
        const double m = std::min(inset, (b - a) / 2);
        return std::clamp(v, a + m, b - m);
    };
    if (from.z >= high.z) return {{in(from.x, low.x, high.x), in(from.y, low.y, high.y), high.z}, {0, 0, 1}};
    const double x = std::max({low.x - from.x, from.x - high.x, 0.0}), y = std::max({low.y - from.y, from.y - high.y, 0.0});
    const double z = in(from.z, low.z, high.z);
    if (x >= y) {
        const bool under = from.x < (low.x + high.x) / 2;
        return {{under ? low.x : high.x, in(from.y, low.y, high.y), z}, {under ? -1.0 : 1.0, 0, 0}};
    }
    const bool under = from.y < (low.y + high.y) / 2;
    return {{in(from.x, low.x, high.x), under ? low.y : high.y, z}, {0, under ? -1.0 : 1.0, 0}};
}
// The hand flat on that place: fingers on ahead over a top, up a side.
inline Grip Laid(Vec shoulder, const Touch& touch, Vec forward) {
    const Vec up{0, 0, 1};
    const Vec toward = Pose::Unit(Pose::Flat(touch.at - shoulder, up), forward);
    const Vec palm = touch.normal * -1.0;
    const Vec along = touch.normal.z > 0.7 ? toward : up + toward * 0.2;
    return {Pose::Unit(Pose::Flat(along, palm), toward), palm};
}

// The hand on a container something has been taken from: out to it, there while more is being taken, and back.
inline constexpr double kLinger = 0.7;  // after the last thing taken, or after arriving if that was later
inline double RestArrives(bool crouching) { return (crouching ? kCrouchTime : 0.0) + kReachTime; }
inline double RestLet(double last, bool crouching) { return std::max(last, RestArrives(crouching)) + kLinger; }

struct Resting {
    double arm = 0, curl = 0;
    bool done = false;  // the arm is back
};
// `t` seconds in; `let` is when it comes away.
inline Resting Rest(double t, bool crouching, double let) {
    const double start = crouching ? kCrouchTime : 0.0;
    const auto out = [&](double at) { return at < start ? 0.0 : Ease((at - start) / kReachTime); };
    if (t < let) return {out(t), 0.15, false};
    const double back = Ease((t - let) / kReturnTime);
    return {out(let) * (1.0 - back), 0.15, t - let >= kReturnTime};
}
// The time on the way out at which the arm had got `arm` of the way, to carry on from when more is taken as it goes back.
inline double RestResume(double arm, bool crouching) {
    const double a = std::clamp(arm, 0.0, 1.0);
    const double u = 0.5 - std::sin(std::asin(1.0 - 2.0 * a) / 3.0);
    return (crouching ? kCrouchTime : 0.0) + kReachTime * u;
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
