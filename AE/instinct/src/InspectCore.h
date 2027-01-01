#pragma once
// Looking a loose item over: how the button is shared with the game, how the motion runs and where the camera goes.
// Plain maths, no game types. The idea follows the Skyrim mod Item Inspection by W1terr; the code is our own.
#include <algorithm>

namespace Scintilla::Inspect {

// Inspecting is on the action button, held. With a loose item on offer the button is kept from the game, which would
// pick the thing up to carry it: a tap is pressed for the game once let go, and it takes the item as it always does.
inline constexpr double kHold = 0.4;

class Gate {
public:
    struct Seen {
        bool keep = false;    // the button is not to be shown to the game
        bool tapped = false;  // let go in time: press it for the game
        bool held = false;    // held long enough: inspect now
    };
    Seen Step(bool down, bool armed, double dt) {
        const bool pressed = down && !was;
        was = down;
        if (state == State::Idle) {
            if (pressed && armed) {
                state = State::Waiting;
                time = 0;
            } else if (down)
                state = State::Theirs;  // already down when the item came up: leave it with the game
        } else if (state == State::Waiting) {
            if (!down) {
                state = State::Idle;
                return {armed, true, false};
            }
            time += dt;
            if (time >= kHold) {
                state = State::Used;
                return {true, false, armed};
            }
        } else if (!down)
            state = State::Idle;
        return {state == State::Waiting || state == State::Used || (state == State::Idle && armed), false, false};
    }
    void Reset() { *this = {}; }

private:
    enum class State { Idle, Waiting, Used, Theirs };
    State state = State::Idle;
    bool was = false;
    double time = 0;
};

inline constexpr double kCrouch = 0.45, kReach = 0.55, kGrip = 0.15, kLift = 0.6;  // on the way out
inline constexpr double kStow = 0.6, kAway = 0.4;                                  // into the pack

inline double Ease(double u) {
    u = std::clamp(u, 0.0, 1.0);
    return u * u * (3 - 2 * u);
}

struct Pose {
    double arm = 0;   // 0 where the animation has it, 1 where we want it
    double lift = 0;  // 0 with the hand at the item, 1 held up to be looked at
    double stow = 0;  // 0 held up, 1 at the hip
    double curl = 0;  // how closed the fingers are
    bool done = false;
};

// `t` seconds after the button. `reaching` is false when the item is past the arm and flies to the hand instead.
inline double HeldFrom(bool crouching, bool reaching) {
    return reaching ? (crouching ? kCrouch : 0.0) + kReach + kGrip + kLift : kLift;
}
inline Pose Out(double t, bool crouching, bool reaching) {
    if (!reaching) return {Ease(t / kLift), Ease(t / kLift), 0, 0.15 + 0.5 * Ease(t / kLift), false};
    if (crouching) {
        if (t < kCrouch) return {};
        t -= kCrouch;
    }
    if (t < kReach) return {Ease(t / kReach), 0, 0, 0.15, false};
    t -= kReach;
    if (t < kGrip) return {1, 0, 0, 0.15 + 0.5 * Ease(t / kGrip), false};
    t -= kGrip;
    return {1, Ease(t / kLift), 0, 0.65, false};
}
// Put back: the way out, run backwards from being held.
inline Pose Back(double t, bool crouching, bool reaching) {
    const double from = HeldFrom(crouching, reaching);
    if (t >= from) return {0, 0, 0, 0, true};
    return Out(from - t, crouching, reaching);
}
// Kept: down to the hip, and the arm away.
inline Pose Away(double t) {
    if (t < kStow) return {1, 1, Ease(t / kStow), 0.8, false};
    t -= kStow;
    if (t < kAway) return {1 - Ease(t / kAway), 1, 1, 0.8 * (1 - Ease(t / kAway)), false};
    return {0, 1, 1, 0, true};
}

// Where the camera stands from the item: back along the view, across to the right and up, in game units. Over the
// right shoulder, so the character is to the left of what is looked at.
// These are where it starts: each can be moved in the menu, and it stays where it is put. The view is brought round
// behind them and held at `tilt` (down, in radians), so the picture is the same every time.
struct Stand { double back = 96.0, right = 22.0, up = 12.0, tilt = 0.21; };
inline constexpr double kHoldAhead = 28.0, kHoldRight = 15.0, kHoldUp = 98.0, kHoldLow = 66.0;  // from the feet

// Held up, a thing floats over the hand: its middle clear of the palm by its whole reach, however it is turned.
inline constexpr double kClear = 9.0, kWidest = 40.0;
inline double Float(double reach, double under) { return std::max(0.0, std::min(reach, kWidest) + kClear - under); }

inline constexpr double kNearest = 0.6, kFarthest = 2.2, kZoomSpeed = 0.9, kSpinSpeed = 2.6, kTiltSpeed = 2.0,
                        kTiltMost = 1.5;
struct Turned {
    double spin = 0, tilt = 0, zoom = 1.0;
    // `x` and `y` are the right stick, `nearer` and `farther` the triggers.
    void Step(double x, double y, bool nearer, bool farther, double dt) {
        const auto past = [](double v) { return v > 0.2 ? (v - 0.2) / 0.8 : v < -0.2 ? (v + 0.2) / 0.8 : 0.0; };
        spin += past(x) * kSpinSpeed * dt;
        tilt = std::clamp(tilt + past(y) * kTiltSpeed * dt, -kTiltMost, kTiltMost);
        zoom = std::clamp(zoom + ((farther ? 1.0 : 0.0) - (nearer ? 1.0 : 0.0)) * kZoomSpeed * dt, kNearest, kFarthest);
    }
};

// A gun is not floated: they take it in their hands and hold it where the item would be, its muzzle turned across
// them by `kGunAcross` so that its side shows.
inline constexpr double kGunAcross = 1.0;

// Turning it in the hands: over about its own length, and the muzzle up or down. No further than wrists go.
inline constexpr double kRollMost = 1.15, kTipMost = 0.45, kRollSpeed = 1.8, kTipSpeed = 1.1;
struct GunTurn {
    double roll = 0, tip = 0;
    void Step(double x, double y, double dt) {
        const auto past = [](double v) { return v > 0.2 ? (v - 0.2) / 0.8 : v < -0.2 ? (v + 0.2) / 0.8 : 0.0; };
        roll = std::clamp(roll + past(x) * kRollSpeed * dt, -kRollMost, kRollMost);
        tip = std::clamp(tip + past(y) * kTipSpeed * dt, -kTipMost, kTipMost);
    }
};

}
