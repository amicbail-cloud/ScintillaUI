#pragma once
// Cover and leaning. Lean mode, after Alien: Isolation: while the button is held the character stays put and the left stick leans them,
// further the harder it is pushed. Pushing up while crouched stands up to see over,
// and letting go crouches again. Plain logic, no game types.
#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace Scintilla::Cover {

inline constexpr double kMostLean = 48.0;                  // how far the gun moves at full stick, game units
inline constexpr double kTilt = 0.17;                      // radians of body tilt at full stick
inline constexpr double kDead = 0.2, kFull = 0.95;         // the part of the stick's travel that counts
inline constexpr double kStand = 0.4, kStay = 0.15;        // how far up stands them, and how far keeps them up

inline double Stick(double v) {
    if (!std::isfinite(v)) return 0;
    return std::copysign(std::clamp((std::abs(v) - kDead) / (kFull - kDead), 0.0, 1.0), v);
}

// The lean button does two jobs while cover is being tried: a tap takes or leaves cover, a hold leans.
inline constexpr double kTapTime = 0.2;
class TapHold {
public:
    struct Press { bool tapped = false, holding = false; };
    Press Step(bool down, double dt) {
        Press press;
        if (down) {
            time_ += std::fmax(0.0, dt);
            down_ = true;
            press.holding = time_ >= kTapTime;
        } else {
            press.tapped = down_ && time_ < kTapTime;
            down_ = false;
            time_ = 0;
        }
        return press;
    }
    void Reset() { down_ = false; time_ = 0; }
private:
    bool down_ = false;
    double time_ = 0;
};

// Taking cover. Walls are found with rays: ray(x, y, z, dirX, dirY, reach) gives how far along the first solid
// thing is, or nothing if the whole reach is clear. Directions are level and of length one.
inline constexpr double kReach = 70.0;                  // the furthest a wall can be taken from, game units (1 m)
inline constexpr double kKnee = 40.0, kHeadHeight = 100.0;
inline constexpr double kCornerReach = 70.0, kPastEdge = 22.0, kMostStep = 90.0;

struct Wall {
    double nx = 0, ny = 1;  // out of the wall, towards the character
    double px = 0, py = 0;  // a point on it
    bool tall = true;       // hides them standing; otherwise it is crouched cover
    double Away(double x, double y) const { return (x - px) * nx + (y - py) * ny; }
    // With their back to it, the character's right.
    double RightX() const { return ny; }
    double RightY() const { return -nx; }
};

template <class Ray>
std::optional<Wall> FindWall(double x, double y, double z, Ray&& ray) {
    double best = 1e9, angle = 0, height = 0;
    for (const double h : {kKnee, kHeadHeight})
        for (int i = 0; i < 24; ++i) {
            const double a = i * std::numbers::pi / 12.0;
            if (const auto d = ray(x, y, z + h, std::sin(a), std::cos(a), kReach); d && *d < best) {
                best = *d;
                angle = a;
                height = h;
            }
        }
    if (best > kReach) return std::nullopt;
    // Its face, from where rays either side land. A thing with nothing either side is a post, not cover.
    const double cx = x + std::sin(angle) * best, cy = y + std::cos(angle) * best;
    double ex[2]{cx, cx}, ey[2]{cy, cy};
    int beside = 0;
    for (int i = 0; i < 2; ++i) {
        const double a = angle + (i ? 0.21 : -0.21);
        const auto d = ray(x, y, z + height, std::sin(a), std::cos(a), kReach + 20.0);
        if (!d || std::abs(*d - best) > 25.0) continue;
        ex[i] = x + std::sin(a) * *d;
        ey[i] = y + std::cos(a) * *d;
        ++beside;
    }
    const double tx = ex[1] - ex[0], ty = ey[1] - ey[0], length = std::hypot(tx, ty);
    if (!beside || length < 1.0) return std::nullopt;
    Wall wall{-ty / length, tx / length, cx, cy, true};
    if (wall.Away(x, y) < 0) { wall.nx = -wall.nx; wall.ny = -wall.ny; }
    const double into = wall.Away(x, y) + 25.0;
    if (!ray(x, y, z + kHeadHeight, -wall.nx, -wall.ny, into)) {
        if (!ray(x, y, z + kKnee, -wall.nx, -wall.ny, into)) return std::nullopt;
        wall.tall = false;
    }
    return wall;
}

// How far along the wall, to the character's right (side 1) or left (-1), it ends. Nothing if it carries on, or if
// something is in the way of getting there.
template <class Ray>
std::optional<double> FindCorner(double x, double y, double z, const Wall& wall, int side, Ray&& ray) {
    const double tx = wall.RightX() * side, ty = wall.RightY() * side, h = z + kHeadHeight;
    for (double along = 10.0; along <= kCornerReach; along += 5.0) {
        if (ray(x, y, h, tx, ty, along)) return std::nullopt;
        const double ax = x + tx * along, ay = y + ty * along;
        if (!ray(ax, ay, h, -wall.nx, -wall.ny, wall.Away(ax, ay) + 40.0)) return along;
    }
    return std::nullopt;
}

// How far to step out to clear an edge that far along.
inline double StepOut(double edge) { return std::min(kMostStep, edge + kPastEdge); }

// What a push of the stick (or WASD) means in cover, given where in the world it points.
enum class Push { None, Leave, Right, Left };
inline Push Meaning(const Wall& wall, double dirX, double dirY) {
    if (dirX * wall.nx + dirY * wall.ny > 0.75) return Push::Leave;
    const double along = dirX * wall.RightX() + dirY * wall.RightY();
    return along > 0.5 ? Push::Right : along < -0.5 ? Push::Left : Push::None;
}

class Anchor {
public:
    static constexpr double kSpeed = 10.0;

    void Step(bool held, double x, double y, bool crouched, double dt) {
        const double want = held ? Stick(x) : 0.0;
        lean_ += (want - lean_) * (1.0 - std::exp(-kSpeed * std::fmax(0.0, dt)));
        if (!held && std::abs(lean_) < 0.005) lean_ = 0;
        // Once up, the game no longer says crouched, so having stood them up counts as crouched.
        const double to = held && (crouched || up_) ? std::fmax(0.0, Stick(y)) : 0.0;
        // All the way up or not at all: the game stands them with its own animation.
        up_ = to > (up_ ? kStay : kStand);
    }
    void Reset() { lean_ = 0; up_ = false; }
    bool Up() const { return up_; }                                  // whether the game should have them standing
    double Amount() const { return lean_; }                          // -1 full left to 1 full right
    int Side() const { return lean_ < 0 ? -1 : 1; }
    double Offset() const { return lean_ * kMostLean; }              // sideways, right positive
    // The camera is over the leaning shoulder by half stick.
    double View() const { return std::min(1.0, std::abs(lean_) * 2.0); }

private:
    double lean_ = 0;
    bool up_ = false;
};

}
