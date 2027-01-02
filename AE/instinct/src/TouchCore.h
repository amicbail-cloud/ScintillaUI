#pragma once
// A free hand resting on a wall beside the character, or both hands on one straight ahead. Plain maths, no game types. The idea follows the Skyrim mods
// that do this; the code is our own.
#include "PoseCore.h"
#include <optional>

namespace Scintilla::Pose {

// Where the feelers go, in game units: how far ahead of the body's middle, and how high above the feet.
inline constexpr double kFeelBack = 4.0, kFeelFront = 26.0, kFeelHigh = 95.0, kFeelLow = 70.0;
inline constexpr double kFeelReach = 56.0, kFeelLength = 80.0;  // a wall further off than the reach is left alone
inline constexpr double kFeelCrouch = 30.0;                      // how much lower everything is felt for, crouched
// Straight ahead: a feeler from each shoulder and one low in the middle. Hands go up closer than they reach out.
inline constexpr double kShoulder = 14.0, kAheadReach = 36.0, kAheadKeep = 46.0;

struct Wall {
    double distance = 0;  // out from the body's middle, beside the hand
    double slant = 0;     // how much further out the wall is per unit forwards
};

// Three feelers to one side: two at shoulder height, one lower. A wall is something all three meet in a line; a post,
// a rail or a table edge is not.
inline std::optional<Wall> FindWall(std::optional<double> back, std::optional<double> front, std::optional<double> low) {
    if (!back || !front || !low) return std::nullopt;
    const double slant = (*front - *back) / (kFeelFront - kFeelBack);
    if (std::abs(slant) > 1.0) return std::nullopt;  // more than 45 degrees to the way the body faces
    const double middle = (*back + *front) / 2;
    if (std::abs(*low - middle) > 14.0 || middle > kFeelReach) return std::nullopt;
    return Wall{middle, slant};
}

// Which hand is on a wall, and how far it has got there.
struct Touch {
    int side = 0;       // -1 left, 1 right
    double amount = 0;  // 0 where the animation has the arm, 1 on the wall
    Wall wall;
    double seen = 0, lost = 0;

    void Step(double dt, bool able, std::optional<Wall> left, std::optional<Wall> right) {
        if (!able) left = right = std::nullopt;
        const auto& mine = side < 0 ? left : right;
        if (side != 0 && mine) {
            lost = 0;
            const double k = 1 - std::exp(-10.0 * dt);
            wall.distance += (mine->distance - wall.distance) * k;
            wall.slant += (mine->slant - wall.slant) * k;
        } else if (side != 0)
            lost += dt;
        // A moment's gap, such as a window frame, does not take the hand away.
        const bool hold = side != 0 && able && lost < 0.2;
        amount = Approach(amount, hold ? 1.0 : 0.0, hold ? 5.0 : 7.0, dt);
        if (side != 0 && !hold && amount < 0.02) side = 0;
        if (side != 0) return;
        // A new wall has to be there a little while first.
        if (!left && !right) { seen = 0; return; }
        seen += dt;
        if (seen < 0.25) return;
        side = !right || (left && left->distance <= right->distance) ? -1 : 1;
        wall = side < 0 ? *left : *right;
        amount = 0;
        seen = lost = 0;
    }
};

// A wall straight ahead, told from how far off it is in front of each shoulder and low down. `distance` is ahead of
// the body's middle and `slant` how much further it is per unit to the right. Once the hands are on it, it may be a
// little further off before they leave.
inline std::optional<Wall> FindWallAhead(std::optional<double> left, std::optional<double> right,
    std::optional<double> low, bool touching) {
    if (!left || !right || !low) return std::nullopt;
    const double slant = (*right - *left) / (2 * kShoulder);
    if (std::abs(slant) > 0.6) return std::nullopt;  // more than about 30 degrees off straight
    const double middle = (*left + *right) / 2;
    if (std::abs(*low - middle) > 14.0 || middle > (touching ? kAheadKeep : kAheadReach)) return std::nullopt;
    return Wall{middle, slant};
}

// Running at a wall, the hands come up to meet it rather than waiting. By the time it is reached they may have slowed,
// so what counts is how fast they were going a moment ago.
inline constexpr double kBraceSpeed = 220.0, kBraceHold = 0.6;
inline double RecentSpeed(double recent, double speed, double dt) { return std::max(speed, recent - 900.0 * dt); }

// Both hands on the wall ahead.
struct Press {
    bool on = false;
    double amount = 0;
    Wall wall;
    double seen = 0, lost = 0;
    double hurry = 0;  // time left of a brace, while the hands come up quickly

    void Step(double dt, bool able, std::optional<Wall> found, bool rushing = false) {
        if (!able) found = std::nullopt;
        hurry = std::max(0.0, hurry - dt);
        if (rushing && found && !on) {
            on = true;
            wall = *found;
            amount = 0;
            seen = lost = 0;
            hurry = kBraceHold;
        }
        if (on && found) {
            lost = 0;
            const double k = 1 - std::exp(-10.0 * dt);
            wall.distance += (found->distance - wall.distance) * k;
            wall.slant += (found->slant - wall.slant) * k;
        } else if (on)
            lost += dt;
        const bool hold = on && able && lost < 0.2;
        amount = Approach(amount, hold ? 1.0 : 0.0, hold ? (hurry > 0 ? 14.0 : 5.0) : 7.0, dt);
        if (on && !hold && amount < 0.02) on = false;
        if (on) return;
        if (!found) { seen = 0; return; }
        seen += dt;
        if (seen < 0.25) return;
        on = true;
        wall = *found;
        amount = 0;
        seen = lost = 0;
    }
};

// Where one hand is wanted: how far it has got, the spot on the wall, the way into the wall, and how much of this is
// for a wall ahead rather than one beside.
struct HandAt { double amount = 0; Vec point, into; double ahead = 0; };

// A hand on its way from a wall beside to one ahead, or back, moves between the two rather than jumping.
inline HandAt Blend(const HandAt& beside, const HandAt& ahead) {
    const double total = beside.amount + ahead.amount;
    if (total < 1e-6) return {};
    const double w = ahead.amount / total;
    const Vec into = beside.into * (1 - w) + ahead.into * w;
    const double l = Length(into);
    return {std::max(beside.amount, ahead.amount), beside.point * (1 - w) + ahead.point * w,
        l > 1e-6 ? into * (1.0 / l) : ahead.into, w};
}

inline Vec Unit(Vec a, Vec otherwise = {0, 0, 1}) {
    const double l = Length(a);
    return l > 1e-6 ? a * (1.0 / l) : otherwise;
}
inline Vec Flat(Vec a, Vec normal) { return a - normal * Dot(a, normal); }  // without its part along a unit normal

// The turn about a unit axis that takes `from` to `to`, both seen end on along that axis.
inline double AngleAbout(Vec axis, Vec from, Vec to) {
    const Vec a = Flat(from, axis), b = Flat(to, axis);
    if (Length(a) < 1e-6 || Length(b) < 1e-6) return 0;
    return std::atan2(Dot(Cross(a, b), axis), Dot(a, b));
}

struct Turning { Vec axis{0, 0, 1}; double angle = 0; };
inline Mat Matrix(const Turning& t, double share = 1.0) { return AboutAxis(t.axis, t.angle * share); }

// An arm keeps a slight bend however far off the thing is, so it never locks straight.
inline constexpr double kStretch = 0.93;

// Bends the elbow (turning the forearm about it) until the wrist is `reach` from the shoulder.
inline Turning BendElbow(Vec shoulder, Vec elbow, Vec wrist, double reach, Vec forward) {
    const Vec up = shoulder - elbow, down = wrist - elbow;
    const double a = Length(up), b = Length(down);
    if (a < 1e-3 || b < 1e-3) return {};
    const double d = std::clamp(reach, std::abs(a - b) + 0.15 * std::min(a, b), kStretch * (a + b));
    const double want = std::acos(std::clamp((a * a + b * b - d * d) / (2 * a * b), -1.0, 1.0));
    const double now = std::acos(std::clamp(Dot(up, down) / (a * b), -1.0, 1.0));
    // A straight arm has no bend to go by: it folds with the wrist coming forwards.
    Vec axis = Cross(up, down);
    axis = Length(axis) > 0.02 * a * b ? Unit(axis) : Unit(Cross(Unit(down * -1.0), forward));
    return {axis, want - now};
}

// The turn that points `from` along `to`.
inline Turning Point(Vec from, Vec to) {
    const Vec a = Unit(from), b = Unit(to);
    const Vec axis = Cross(a, b);
    const double s = Length(axis), c = Dot(a, b);
    if (s < 1e-6) {
        if (c > 0) return {};
        return {Unit(Cross(a, std::abs(a.z) < 0.9 ? Vec{0, 0, 1} : Vec{1, 0, 0})), std::numbers::pi};
    }
    return {axis * (1.0 / s), std::atan2(s, c)};
}

// Axis and angle of a rotation, so that part of it can be taken.
inline Turning Axis(const Mat& m) {
    double w, x, y, z;
    const double trace = m[0][0] + m[1][1] + m[2][2];
    if (trace > 0) {
        const double s = std::sqrt(trace + 1) * 2;
        w = s / 4; x = (m[2][1] - m[1][2]) / s; y = (m[0][2] - m[2][0]) / s; z = (m[1][0] - m[0][1]) / s;
    } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
        const double s = std::sqrt(1 + m[0][0] - m[1][1] - m[2][2]) * 2;
        w = (m[2][1] - m[1][2]) / s; x = s / 4; y = (m[0][1] + m[1][0]) / s; z = (m[0][2] + m[2][0]) / s;
    } else if (m[1][1] > m[2][2]) {
        const double s = std::sqrt(1 + m[1][1] - m[0][0] - m[2][2]) * 2;
        w = (m[0][2] - m[2][0]) / s; x = (m[0][1] + m[1][0]) / s; y = s / 4; z = (m[1][2] + m[2][1]) / s;
    } else {
        const double s = std::sqrt(1 + m[2][2] - m[0][0] - m[1][1]) * 2;
        w = (m[1][0] - m[0][1]) / s; x = (m[0][2] + m[2][0]) / s; y = (m[1][2] + m[2][1]) / s; z = s / 4;
    }
    if (w < 0) { w = -w; x = -x; y = -y; z = -z; }
    const double l = std::sqrt(x * x + y * y + z * z);
    if (l < 1e-9) return {};
    return {{x / l, y / l, z / l}, 2 * std::atan2(l, w)};
}

// Which way the fingers point and the palm faces, told from where the finger bones are. `tip` is the thumb's, which
// lies to the palm's side of the hand.
struct HandWays { Vec fingers, palm; };
inline HandWays Ways(Vec wrist, Vec index, Vec middle, Vec little, Vec thumbTip) {
    const Vec fingers = Unit(middle - wrist);
    Vec palm = Unit(Flat(Cross(fingers, index - little), fingers));
    if (Dot(palm, thumbTip - wrist) < 0) palm = palm * -1.0;
    return {fingers, palm};
}

// What a wrist and forearm can do, in radians.
inline constexpr double kWristMost = 1.2,  // the hand off the line of the forearm, about 70 degrees
    kTwistMost = 1.75;                     // the forearm turned about itself, about 100 degrees

// Which way the elbow goes for a reach along `reach` (a unit way from the shoulder to the wrist): down and a little out
// for most things, back and out for what is low, further out for what is high. The result is square to `reach`.
inline Vec ElbowPole(Vec reach, Vec forward, Vec outward) {
    const Vec up{0, 0, 1};
    const double down = std::clamp(-reach.z, 0.0, 1.0), high = std::clamp(reach.z, 0.0, 1.0);
    const Vec wanted = outward * (0.45 + 0.4 * high) + up * (-1.0 + 0.9 * down + 0.3 * high) - forward * (0.2 + 0.8 * down);
    const Vec pole = Flat(wanted, reach), spare = Flat(outward, reach);
    // Reaching nearly the way the elbow would go leaves little square to it: out to the side takes over, gradually.
    return Unit(pole + spare * std::max(0.0, 0.5 - Length(pole)), Unit(spare, up * -1.0));
}

// The turn `now`, counted the same way round as `before`, so that one near half a circle does not flip to the other.
inline double Unwrap(double before, double now) {
    const double next = before + std::remainder(now - before, 2.0 * std::numbers::pi);
    return std::abs(next) > 1.5 * std::numbers::pi ? std::remainder(next, 2.0 * std::numbers::pi) : next;
}

// The nearest hand the wrist will allow on a forearm lying along `forearm`.
inline HandWays BentNoFurther(const HandWays& want, Vec forearm, double most = kWristMost) {
    const Vec f = Unit(want.fingers), a = Unit(forearm);
    const double angle = std::acos(std::clamp(Dot(f, a), -1.0, 1.0));
    if (angle <= most) return want;
    const Mat m = AboutAxis(Point(f, a).axis, angle - most);
    return {Apply(m, f), Apply(m, want.palm)};
}

// The rotation taking one pair of ways to another.
inline Mat Between(const HandWays& from, const HandWays& to) {
    const auto frame = [](const HandWays& h) {
        const Vec f = Unit(h.fingers), p = Unit(Flat(h.palm, f)), q = Cross(f, p);
        return Mat{{{f.x, p.x, q.x}, {f.y, p.y, q.y}, {f.z, p.z, q.z}}};
    };
    return Multiply(frame(to), Transpose(frame(from)));
}

}
