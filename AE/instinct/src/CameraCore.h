#pragma once
// Where our camera goes when it leaves the game's place to look an item over, and how it keeps off walls. Pure, and tested.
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

}
