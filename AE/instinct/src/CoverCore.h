#pragma once
// Lean mode, after Alien: Isolation: while the button is held the character stays put and the left stick leans them,
// further the harder it is pushed. Pushing up while crouched stands up to see over,
// and letting go crouches again. Plain logic, no game types.
#include <algorithm>
#include <cmath>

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

// The kind of cover an edge of the navmesh gives, from its data: 1 ledge, 2 crouch, 3 narrow, 4 low, 5 mid, 6 high.
inline int EdgeType(unsigned data) { return static_cast<int>(data & 0xFu); }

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
