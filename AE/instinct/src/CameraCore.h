#pragma once
// Where our camera goes when it leaves the game's place: to look an item over, and in cover. Pure, and tested.
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace Scintilla::Camera {

using At = std::array<double, 3>;

inline constexpr double kMargin = 8.0;  // kept off whatever is in the way

// `there` drawn in towards `from` until it is no further off than `room`.
inline At Within(const At& from, const At& there, double room) {
    const double dx = there[0] - from[0], dy = there[1] - from[1], dz = there[2] - from[2];
    const double length = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (length <= room || length <= 0) return there;
    const double share = std::max(0.0, room) / length;
    return {from[0] + dx * share, from[1] + dy * share, from[2] + dz * share};
}

// How far out a camera can be that is looked for every frame. Something in the way on any recent frame counts, so a
// check that finds it one frame and not the next does not shake the camera. It comes in quickly and goes out slowly.
struct Room {
    static constexpr double kMemory = 0.35, kIn = 14.0, kOut = 4.0, kLeast = 55.0;  // seconds, per second, units
    // `hit` is how far off the thing in the way was found, if one was. `wanted` is how far out the camera would go.
    double Step(std::optional<double> hit, double wanted, double now, double dt) {
        const double clear = hit ? std::clamp(*hit - kMargin, std::min(kLeast, wanted), wanted) : wanted;
        if (!held) {
            held = least = clear;
            since = now;
            return *held;
        }
        if (clear <= least + 0.5 || now - since > kMemory) {
            least = clear;
            since = now;
        }
        const double goal = std::min(least, wanted);
        *held += (goal - *held) * (1.0 - std::exp(-(goal < *held ? kIn : kOut) * dt));
        return *held;
    }
    void Reset() { held.reset(); }

    std::optional<double> held;
    double least = 0, since = 0;
};

// In cover the camera is set from their head, so that they stay in the picture however they stand or lean: back along
// the view, over one shoulder and a little above.
inline constexpr double kOverShoulder = 35.0, kAboveHead = 12.0;
inline constexpr double kNearestBack = 90.0, kFarthestBack = 160.0;
inline constexpr double kHeadStanding = 115.0, kHeadCrouched = 75.0;  // above the feet, until the head is found
inline constexpr double kFill = 0.3;   // how far from the middle to the edge of the picture the head is put
inline constexpr double kEdge = 0.4;   // and how far out it may be seen before the camera is moved after it
inline constexpr double kMostAfter = 40.0, kAfterShare = 0.2;  // units at most, and how much of the miss each time

// `ahead` is the way the camera looks and `right` the right of the picture, both of length one. `side` is -1 for the
// left shoulder to 1 for the right, and `leant` how far a lean has taken them beyond `head`. `wide` is half the width
// of the picture at a distance of one, which aiming narrows: the camera keeps the head inside it.
inline At FromHead(const At& head, const At& ahead, const At& right, double back, double side, double leant,
    double wide = 1.0) {
    const double most = kFill * wide * back;
    const double across = std::clamp(side * kOverShoulder + leant, -most, most);
    return {head[0] - ahead[0] * back + right[0] * across, head[1] - ahead[1] * back + right[1] * across,
        head[2] - ahead[2] * back + right[2] * across + kAboveHead};
}

// The sum above is checked against the picture: where the head was seen, -1 for its left edge to 1 for its right. The
// camera is moved on after a head too near the side, `carried` units so far, and left alone once it is in.
inline double After(double carried, double seen, double wide, double back) {
    const double past = seen - std::clamp(seen, -kEdge, kEdge);
    return std::clamp(carried + past * wide * back * kAfterShare, -kMostAfter, kMostAfter);
}

}
