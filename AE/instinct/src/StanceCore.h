#pragma once
// Settling against a wall: stood still side on to one, a shoulder goes to it; with it behind, the back does. Moving,
// aiming or firing comes straight off it. Plain logic, no game types.
#include "TouchCore.h"

namespace Scintilla::Stance {
using Pose::Vec;
using Pose::Wall;

enum class Against { Nothing, Left, Right, Back };

inline constexpr double kSettle = 0.5,  // stood still this long before settling
    kStill = 8.0,                       // game units a second, under which the character is stood still
    kStickDead = 0.2,                   // the left stick past this is a wish to move
    kSideNear = 46.0, kBackNear = 46.0;  // a wall further than this from the body's middle is not leant on

struct Seen {
    std::optional<Wall> left, right, back;
    bool cameraBehind = false;  // the camera is on the wall's side of them, where leaning back would fill the view
};

struct Lean {
    Against against = Against::Nothing;
    double amount = 0;  // 0 stood as the animation has it, 1 on the wall
    double distance = 0, slant = 0;
    double still = 0, lost = 0;

    static const std::optional<Wall>& Of(const Seen& seen, Against side) {
        return side == Against::Left ? seen.left : side == Against::Right ? seen.right : seen.back;
    }

    void Step(double dt, bool able, double speed, double stick, const Seen& seen) {
        const bool busy = !able || speed > kStill || stick > kStickDead;
        still = busy ? 0 : still + dt;
        if (against == Against::Nothing) {
            amount = 0;
            if (still < kSettle) return;
            Against next = Against::Nothing;
            if (seen.back && seen.back->distance <= kBackNear && !seen.cameraBehind)
                next = Against::Back;
            else {
                const bool left = seen.left && seen.left->distance <= kSideNear;
                const bool right = seen.right && seen.right->distance <= kSideNear;
                if (left && (!right || seen.left->distance <= seen.right->distance)) next = Against::Left;
                else if (right) next = Against::Right;
            }
            if (next == Against::Nothing) return;
            against = next;
            distance = Of(seen, next)->distance;
            slant = Of(seen, next)->slant;
            lost = 0;
        }
        const auto& wall = Of(seen, against);
        // Once settled, a little further off does not let go.
        if (wall && wall->distance <= kSideNear + 10.0) {
            lost = 0;
            const double k = 1 - std::exp(-8.0 * std::max(0.0, dt));
            distance += (wall->distance - distance) * k;
            slant += (wall->slant - slant) * k;
        } else
            lost += dt;
        const bool hold = !busy && lost < 0.25;
        amount = Pose::Approach(amount, hold ? 1.0 : 0.0, hold ? 3.5 : 14.0, dt);
        if (!hold && amount < 0.02) {
            against = Against::Nothing;
            amount = 0;
        }
    }
};

// How high the thing leant on goes, felt for at rising heights. `feel` gives how far off it is at a height above the
// feet. Sandbags and car sides stop part way up; a wall goes on past a person's reach, which counts as far up.
inline constexpr double kTopFrom = 30.0, kTopTo = 138.0, kTopStep = 6.0, kBehindTop = 14.0, kNoTop = 1e9;
template <class Feeler>
double TopOf(Feeler&& feel, double distance) {
    double last = -1;
    for (double h = kTopFrom; h <= kTopTo; h += kTopStep) {
        const std::optional<double> hit = feel(h);
        if (hit && *hit <= distance + kBehindTop) last = h;
        else if (last >= 0) return last + kTopStep / 2;
    }
    return kNoTop;
}

// How far to tip a body about its feet, and slide it, so that a part `out` from its middle and `height` up meets a wall
// `distance` from the middle.
struct Reaching { double tilt = 0, slide = 0; };
inline constexpr double kMostTilt = 0.24, kMostSlide = 14.0, kFlesh = 6.0;
inline Reaching Meet(double distance, double out, double height) {
    const double gap = distance - out - kFlesh;
    if (gap <= 0 || height < 10) return {};
    const double tilt = std::min(kMostTilt, std::asin(std::min(1.0, gap / height)));
    return {tilt, std::clamp(gap - height * std::sin(tilt), 0.0, kMostSlide)};
}
}
