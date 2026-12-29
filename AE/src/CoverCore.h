#pragma once
// Lean mode, after Alien: Isolation: while the button is held the character stays put and the left stick leans them,
// further the harder it is pushed. Pushing up while crouched rises to see over, as far as the stick is pushed. Plain logic, no game types.
#include <algorithm>
#include <cmath>

namespace Scintilla::Cover {

inline constexpr double kMostLean = 48.0;                  // how far the gun moves at full stick, game units
inline constexpr double kTilt = 0.17;                      // radians of body tilt at full stick
inline constexpr double kDead = 0.2, kFull = 0.95;         // the part of the stick's travel that counts
inline constexpr double kStandAt = 0.55, kCrouchAt = 0.45; // share of the way up: the stance changes past these
inline constexpr double kUsualRise = 35.0;                 // head height, standing over crouched, until seen

inline double Stick(double v) {
    if (!std::isfinite(v)) return 0;
    return std::copysign(std::clamp((std::abs(v) - kDead) / (kFull - kDead), 0.0, 1.0), v);
}

class Anchor {
public:
    static constexpr double kSpeed = 10.0;

    void Step(bool held, double x, double y, bool crouched, double dt) {
        const double want = held ? Stick(x) : 0.0;
        lean_ += (want - lean_) * (1.0 - std::exp(-kSpeed * std::fmax(0.0, dt)));
        if (!held && std::abs(lean_) < 0.005) lean_ = 0;
        // Once up, the character is no longer crouched, so having started to rise counts as crouched.
        const bool can = held && (crouched || rise_ > 0);
        const double to = can ? std::fmax(0.0, Stick(y)) : 0.0;
        rise_ += (to - rise_) * (1.0 - std::exp(-kSpeed * std::fmax(0.0, dt)));
        if (to == 0 && rise_ < 0.005) rise_ = 0;
        up_ = rise_ > (up_ ? kCrouchAt : kStandAt);
    }
    void Reset() { lean_ = rise_ = 0; up_ = false; }
    bool Up() const { return up_; }                                  // the standing animation is wanted
    double Rise() const { return rise_; }                            // 0 crouched to 1 standing
    double Amount() const { return lean_; }                          // -1 full left to 1 full right
    int Side() const { return lean_ < 0 ? -1 : 1; }
    double Offset() const { return lean_ * kMostLean; }              // sideways, right positive
    // The camera is over the leaning shoulder by half stick.
    double View() const { return std::min(1.0, std::abs(lean_) * 2.0); }

private:
    double lean_ = 0, rise_ = 0;
    bool up_ = false;
};

}
