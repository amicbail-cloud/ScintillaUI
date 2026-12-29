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

struct Look { double yaw = 0, pitch = 0; };  // radians: yaw clockwise from the body, pitch downwards

inline constexpr double kHeadYaw = 1.05, kHeadGiveUp = 2.0, kHeadPitch = 0.5;
inline constexpr double kHeadDown = 0.25;  // looking down bends the neck sooner than looking up

// The furthest the head may end up from where the body faces, however the turn came about.
inline constexpr double kMostHeadTurn = 1.15;

// The animation may already have turned the head (the game has head tracking of its own). This is what to add so the
// head ends at `wanted`, or stays as animated when nothing is wanted, and never past the limit either way.
inline double HeadTurn(double animated, double wanted) {
    if (!std::isfinite(animated) || !std::isfinite(wanted)) return 0;
    const double share = std::clamp(std::abs(wanted) / 0.3, 0.0, 1.0);
    return std::clamp(animated + (wanted - animated) * share, -kMostHeadTurn, kMostHeadTurn) - animated;
}

// Where the head should turn for a camera at `cameraYaw` / `cameraPitch`. With the camera round in front of the
// character there is nothing to look at, and the head goes back to straight.
inline Look WantedLook(double bodyYaw, double cameraYaw, double cameraPitch) {
    const double yaw = std::remainder(cameraYaw - bodyYaw, 2.0 * std::numbers::pi);
    if (!std::isfinite(yaw) || !std::isfinite(cameraPitch) || std::abs(yaw) > kHeadGiveUp) return {};
    return {std::clamp(yaw, -kHeadYaw, kHeadYaw), std::clamp(cameraPitch * 0.7, -kHeadPitch, kHeadDown)};
}

// As HeadTurn, for the nod: downwards is positive.
inline double HeadNod(double animated, double wanted) {
    if (!std::isfinite(animated) || !std::isfinite(wanted)) return 0;
    const double share = std::clamp(std::abs(wanted) / 0.15, 0.0, 1.0);
    return std::clamp(animated + (wanted - animated) * share, -kHeadPitch, kHeadDown) - animated;
}

inline double Dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline double Length(Vec a) { return std::sqrt(Dot(a, a)); }
inline Vec Cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

// The shortest turn that takes the direction of `from` to that of `to`.
inline Mat Between(Vec from, Vec to) {
    const Vec axis = Cross(from, to);
    const double s = Length(axis), c = Dot(from, to);
    if (!(s > 1e-9)) return Identity();
    return AboutAxis(axis * (1.0 / s), std::atan2(s, c));
}

// Where the knee goes for the foot to reach `target` from the same hip, bending the way it already does. The leg's
// bones keep their lengths, so a target out of reach is approached as far as the leg goes.
inline Vec Knee(Vec hip, Vec knee, Vec foot, Vec target) {
    const double a = Length(knee - hip), b = Length(foot - knee);
    const Vec way = target - hip;
    const double far_ = Length(way);
    if (!(a > 1e-6) || !(b > 1e-6) || !(far_ > 1e-6)) return knee;
    const Vec u = way * (1.0 / far_);
    const double d = std::clamp(far_, std::abs(a - b) + 0.01, (a + b) * 0.998);
    Vec side = (knee - hip) - u * Dot(knee - hip, u);
    if (!(Length(side) > 1e-6)) return knee;
    side = side * (1.0 / Length(side));
    const double along = (a * a - b * b + d * d) / (2 * d);
    return hip + u * along + side * std::sqrt(std::max(0.0, a * a - along * along));
}

inline double Approach(double now, double want, double speed, double dt) {
    return now + (want - now) * (1.0 - std::exp(-speed * std::max(0.0, dt)));
}

}
