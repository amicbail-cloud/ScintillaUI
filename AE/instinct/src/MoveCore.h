#pragma once
// Third-person movement with a weapon out: run in any direction while the camera stays put. Plain logic, no game
// types. The behaviour follows Skyrim's True Directional Movement; the code is our own.
#include <algorithm>
#include <cmath>
#include <numbers>

namespace Scintilla::Movement {
inline constexpr double kPi = std::numbers::pi;

inline double WrapAngle(double a) { return std::remainder(a, 2.0 * kPi); }

struct Stick { double x = 0, y = 0; };  // y is away from the camera
inline double Length(Stick s) { return std::hypot(s.x, s.y); }

inline constexpr double kDeadZone = 0.10;

struct Gait { bool sprinting = false, inAir = false; };

// How far to turn this frame, towards `delta` radians away. A big turn starts fast and eases off as it arrives;
// sprinting turns quicker, and there is little steering in mid-air.
inline double TurnStep(double delta, double dt, Gait gait, double speed = 1.0) {
    if (!std::isfinite(delta) || !(dt > 0.0)) return 0.0;
    double rate = kPi * std::clamp(speed, 0.25, 3.0);
    if (gait.inAir) rate *= 0.25;
    else rate *= (gait.sprinting ? 2.0 : 1.5) * (1.0 + std::abs(delta));
    const double most = rate * std::min(dt, 0.05);
    return std::clamp(delta, -most, most);
}

// The push handed to the game, which runs the character the way the body faces. Reversing direction, it is cut to
// almost nothing so the turn happens before the run, instead of a wide loop.
inline double Drive(double push, double delta, bool inAir) {
    return !inAir && std::abs(delta) > kPi / 2 ? std::min(push, 0.01) : std::min(push, 1.0);
}

// A thumbstick let go can spring past the middle and read as a small push the other way, which would turn the
// character round. A weak push opposite the last firm one is ignored for a moment.
class Bounce {
public:
    Stick Filter(Stick in, double dt) {
        const double push = Length(in);
        if (push >= kFirm) { last_ = in; since_ = 0; return in; }
        since_ += std::max(dt, 0.0);
        if (push > kDeadZone && since_ < kWindow && Length(last_) > 0 && in.x * last_.x + in.y * last_.y < 0)
            return {};
        return in;
    }
    void Reset() { last_ = {}; since_ = 0; }

private:
    static constexpr double kFirm = 0.5, kWindow = 0.2;
    Stick last_;
    double since_ = 0;
};

// How the character sets off, comes to rest, turns and leans. `start` and `stop` are roughly the seconds from a walk to
// a run and from a run to standing; nothing leaves that to the game. The choice follows the menu's order.
struct Feel { double start = 0, stop = 0, turn = 1, lean = 1; };
inline constexpr Feel kFeels[] = {
    {},                      // the game's own
    {0.35, 0.22, 1.0, 1.0},  // natural
    {0.12, 0.10, 1.4, 0.7},  // quick
    {0.70, 0.40, 0.7, 1.4},  // heavy
};
inline Feel FeelFor(int choice) { return kFeels[std::clamp(choice, 0, 3)]; }

inline constexpr double kSetOff = 0.35;  // the push that starts them from rest: a walk
inline constexpr double kHalt = 0.2;     // braking below this, they stand

// Builds the push up from a walk as they set off, carries them on a step after it is let go, and drops back to a walk
// to turn about.
class Pace {
public:
    Stick Step(Stick in, const Feel& feel, double dt) {
        const double length = Length(in), push = std::min(length, 1.0);
        dt = std::clamp(dt, 0.0, 0.05);
        braking_ = false;
        if (push > kDeadZone) {
            const Stick way{in.x / length, in.y / length};
            if (feel.start > 0 && way.x * way_.x + way.y * way_.y < 0) level_ = std::min(level_, kSetOff);
            way_ = way;
            if (!(feel.start > 0)) level_ = push;
            else {
                const double from = std::max(level_, std::min(push, kSetOff));
                level_ = std::min(push, from + (1.0 - kSetOff) / feel.start * dt);
            }
        } else if (!(feel.stop > 0))
            level_ = 0;
        else {
            level_ -= dt / feel.stop;
            if (level_ < kHalt) level_ = 0;
            braking_ = level_ > 0;
        }
        return {way_.x * level_, way_.y * level_};
    }
    bool Braking() const { return braking_; }
    void Reset() { way_ = {}; level_ = 0; braking_ = false; }

private:
    Stick way_;
    double level_ = 0;
    bool braking_ = false;
};

enum class Mode {
    Off,     // the game runs the camera and movement as usual
    Free,    // ours: the camera orbits and the character faces where they push
    Strafe,  // aiming, locked or attacking: face the camera and use the game's own strafing
};

inline constexpr double kFollowAfter = 1.0;   // seconds of running without touching the camera
inline constexpr double kFollowSpeed = 1.2;   // share of the gap closed, per second
inline constexpr double kFollowUpTo = 2.0;    // radians; running more towards the camera than this leaves it be

// Swings the camera gently round behind a character who is running, once the player has left it alone for a moment.
struct Follow {
    double quiet = 0;
    // `gap` is from the camera's heading to the character's. Returns how far to turn the camera this frame.
    double Step(double gap, bool running, bool looking, double dt) {
        if (!running || looking) {
            quiet = 0;
            return 0;
        }
        quiet += dt;
        gap = WrapAngle(gap);
        if (quiet < kFollowAfter || std::abs(gap) > kFollowUpTo || std::abs(gap) < 0.03) return 0;
        const double in = std::min((quiet - kFollowAfter) * 2.0, 1.0);  // starts gently
        return gap * (1.0 - std::exp(-kFollowSpeed * dt)) * in;
    }
};

struct Situation {
    bool enabled = false, thirdPerson = false, weaponOut = false;
    bool able = false;  // standing, alive and in control: not in a scripted animation or power armour
    bool aiming = false, locked = false, attacking = false;
    bool holstering = false;  // the weapon is on its way back
};

// While the weapon is being put away nothing changes hands: switching halfway made the view jump.
inline Mode Decide(const Situation& s, Mode current = Mode::Off) {
    if (!s.enabled || !s.thirdPerson || !s.weaponOut || !s.able) return Mode::Off;
    if (s.holstering) return current;
    return s.aiming || s.locked || s.attacking ? Mode::Strafe : Mode::Free;
}

// Keeps the body facing the camera for a moment after the last shot or swing, so repeated shots do not spin it.
class AttackHold {
public:
    static constexpr double kSeconds = 1.5;
    bool Step(bool pressed, double dt) {
        left_ = pressed ? kSeconds : std::max(0.0, left_ - std::max(dt, 0.0));
        return left_ > 0;
    }
    void Reset() { left_ = 0; }

private:
    double left_ = 0;
};
}
