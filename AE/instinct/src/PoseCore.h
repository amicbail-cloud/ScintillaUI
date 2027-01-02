#pragma once
// Leaning into turns and turning the head where the camera looks. Plain maths, no game types. The behaviour follows
// Skyrim's True Directional Movement; the code is our own.
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace Scintilla::Pose {

struct Vec { double x = 0, y = 0, z = 0; };
inline Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec operator*(Vec a, double s) { return {a.x * s, a.y * s, a.z * s}; }

using Mat = std::array<std::array<double, 3>, 3>;  // m[row][column]

inline Mat Identity() { return {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}}; }
inline Mat Transpose(const Mat& m) {
    Mat out{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) out[i][j] = m[j][i];
    return out;
}
inline Mat Multiply(const Mat& a, const Mat& b) {
    Mat out{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k) out[i][j] += a[i][k] * b[k][j];
    return out;
}
inline Vec Apply(const Mat& m, Vec v) {
    return {m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z, m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z,
            m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z};
}

// Right-handed turn of `angle` radians about the unit axis.
inline Mat AboutAxis(Vec a, double angle) {
    const double c = std::cos(angle), s = std::sin(angle), t = 1 - c;
    return {{{t * a.x * a.x + c, t * a.x * a.y - s * a.z, t * a.x * a.z + s * a.y},
             {t * a.x * a.y + s * a.z, t * a.y * a.y + c, t * a.y * a.z - s * a.x},
             {t * a.x * a.z - s * a.y, t * a.y * a.z + s * a.x, t * a.z * a.z + c}}};
}

// How far a box with these half sizes reaches from its middle along a unit direction, turned as `rotate` says.
// `transposed` is which way round the engine stores rotations.
inline double Extent(const Mat& rotate, bool transposed, Vec half, Vec along) {
    const double size[3] = {half.x, half.y, half.z};
    double out = 0;
    for (int axis = 0; axis < 3; ++axis) {
        const auto at = [&](int i) { return transposed ? rotate[axis][i] : rotate[i][axis]; };
        out += std::abs(at(0) * along.x + at(1) * along.y + at(2) * along.z) * size[axis];
    }
    return out;
}

// The game's headings: clockwise from +y seen from above.
inline Vec Forward(double heading) { return {std::sin(heading), std::cos(heading), 0}; }
inline Vec Right(double heading) { return {std::cos(heading), -std::sin(heading), 0}; }

// Whether the game's stored rotation has to be transposed to carry a child's offset into the world. Told from a
// parent and child whose positions are both known, so nothing about the engine's layout is assumed.
inline bool Transposed(const Mat& parentRotate, Vec parentAt, double parentScale, Vec childLocal, Vec childAt) {
    const auto miss = [&](const Mat& m) {
        const Vec d = parentAt + Apply(m, childLocal) * parentScale - childAt;
        return d.x * d.x + d.y * d.y + d.z * d.z;
    };
    return miss(Transpose(parentRotate)) < miss(parentRotate);
}

// A stored rotation turned by `turn`, a rotation in the world.
inline Mat Turned(const Mat& stored, const Mat& turn, bool transposed) {
    return transposed ? Multiply(stored, Transpose(turn)) : Multiply(turn, stored);
}

// The head turned by `turn` and nodded by `nod` (down positive), where the animation already has it `animated` round
// from the body. The nod is about the side of the head as it is then: about the side of the body, a head already turned
// rolls over on to one shoulder.
inline Mat HeadAim(double heading, double animated, double turn, double nod) {
    return Multiply(AboutAxis({0, 0, 1}, -turn), AboutAxis(Right(heading + animated), -nod));
}
// Crouched with a weapon up, the stance poses the head for the weapon, and turning it further only cocks it over.
inline bool HeadLeftToStance(bool weaponUp, bool crouched) { return weaponUp && crouched; }
inline constexpr double kUnderfoot = 45.0;  // nearer than this along the floor, which way a thing lies means little

struct Lean { double roll = 0, pitch = 0; };  // radians: roll to the right, pitch forwards

inline constexpr double kRunSpeed = 350.0;  // game units a second
inline constexpr double kMostRoll = 0.17, kMostPitch = 0.09;

// Into a turn by how hard it is (speed times turning rate), and forwards while speeding up.
inline Lean WantedLean(double speed, double turnRate, double acceleration) {
    if (!std::isfinite(speed) || !std::isfinite(turnRate) || !std::isfinite(acceleration)) return {};
    const double pace = std::clamp(speed / kRunSpeed, 0.0, 1.3);
    return {std::clamp(0.05 * turnRate * pace, -kMostRoll, kMostRoll),
            std::clamp(0.05 * acceleration / kRunSpeed, -kMostPitch, kMostPitch)};
}

inline constexpr double kMostClimb = 0.14, kMostDescent = 0.09;

// Into a climb, and back on the way down. `grade` is the height gained for each unit walked.
inline double SlopeLean(double grade, double speed) {
    if (!std::isfinite(grade) || !std::isfinite(speed)) return 0;
    return std::clamp(0.3 * grade, -kMostDescent, kMostClimb) * std::clamp(speed / 100.0, 0.0, 1.0);
}

struct Look { double yaw = 0, pitch = 0; };  // radians: yaw clockwise from the body, pitch downwards

inline constexpr double kHeadYaw = 1.047, kHeadGiveUp = 2.0, kHeadPitch = 0.5;
inline constexpr double kHeadDown = 0.25;  // looking down bends the neck sooner than looking up

// The furthest the head may end up from where the body faces, however the turn came about.
inline constexpr double kMostHeadTurn = 1.047;  // 60 degrees

// The animation may already have turned the head (the game has head tracking of its own). This is what to add so the
// head ends at `wanted`, or stays as animated when nothing is wanted, and never past the limit either way.
inline double HeadTurn(double animated, double wanted) {
    if (!std::isfinite(animated) || !std::isfinite(wanted)) return 0;
    const double share = std::clamp(std::abs(wanted) / 0.3, 0.0, 1.0);
    return std::clamp(animated + (wanted - animated) * share, -kMostHeadTurn, kMostHeadTurn) - animated;
}

// The head's turn for a camera `off` radians round from where the body faces (clockwise). It goes no further than its
// limit, and stays there on the side it went however far round the camera goes: it changes sides only once the camera
// is well over on the other one.
inline constexpr double kHeadSwap = 2.1;
struct HeadHold {
    int side = 0;
    double Step(double off) {
        if (std::abs(off) <= kHeadSwap || side == 0) side = off < 0 ? -1 : 1;
        return std::abs(off) <= kHeadYaw ? off : side * kHeadYaw;
    }
};

// Where the head should turn for a camera at `cameraYaw` / `cameraPitch`. With the camera round in front of the
// character the head stays turned as far as it goes, but no longer nods after the camera.
inline Look WantedLook(HeadHold& hold, double bodyYaw, double cameraYaw, double cameraPitch) {
    const double off = std::remainder(cameraYaw - bodyYaw, 2.0 * std::numbers::pi);
    if (!std::isfinite(off) || !std::isfinite(cameraPitch)) return {};
    const bool front = std::abs(off) > kHeadGiveUp;
    return {hold.Step(off), front ? 0.0 : std::clamp(cameraPitch * 0.7, -kHeadPitch, kHeadDown)};
}

// How much to take off the nod (downwards positive) once `added` has gone on to the animation, so the head stays
// within its limits. Nothing while it is inside them.
inline double NodExcess(double animated, double added) {
    if (!std::isfinite(animated) || !std::isfinite(added)) return 0;
    const double nod = animated + added;
    return std::clamp(nod, -kHeadPitch, kHeadDown) - nod;
}

inline double Dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline double Length(Vec a) { return std::sqrt(Dot(a, a)); }
inline Vec Cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

// Part of the way (0 to 1) from one rotation to another, along the single turn that joins them.
inline Mat Blend(const Mat& from, const Mat& to, double t) {
    const Mat d = Multiply(to, Transpose(from));
    const double angle = std::acos(std::clamp((d[0][0] + d[1][1] + d[2][2] - 1) / 2, -1.0, 1.0));
    const Vec axis{d[2][1] - d[1][2], d[0][2] - d[2][0], d[1][0] - d[0][1]};
    const double size = std::sqrt(axis.x * axis.x + axis.y * axis.y + axis.z * axis.z);
    if (!(size > 1e-9)) return t < 0.5 ? from : to;
    return Multiply(AboutAxis(axis * (1.0 / size), angle * t), from);
}

inline double Approach(double now, double want, double speed, double dt) {
    return now + (want - now) * (1.0 - std::exp(-speed * std::max(0.0, dt)));
}

}
