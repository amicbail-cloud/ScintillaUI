#pragma once
// Target picking and camera maths for lock-on. No game types, so it is tested on its own.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <numbers>
#include <optional>
#include <span>

namespace Scintilla::LockOn {

struct Point { double x = 0, y = 0, z = 0; };
// Radians. yaw grows clockwise from +y (the game's heading), pitch grows downwards.
struct Angles { double yaw = 0, pitch = 0; };
// `off` is how far from the middle of the screen it shows: see AreaOff.
struct Candidate { std::uint32_t id = 0; Angles at; double distance = 0, off = 0; };

inline double Wrap(double radians) { return std::remainder(radians, 2.0 * std::numbers::pi); }

inline Angles AnglesTo(const Point& from, const Point& to) {
    const double dx = to.x - from.x, dy = to.y - from.y, dz = to.z - from.z;
    return {std::atan2(dx, dy), -std::atan2(dz, std::hypot(dx, dy))};
}

inline double AngleBetween(const Angles& a, const Angles& b) {
    return std::hypot(Wrap(a.yaw - b.yaw), a.pitch - b.pitch);
}

// Shots faster than this, in game units a second, arrive before anything can step out of the way.
inline constexpr double kSlowShot = 15000.0;
inline constexpr double kLongestLead = 1.5;  // seconds; past this the target will have changed course anyway

// Where to aim so that a slow shot from `from` meets something at `at` moving at (vx, vy) units a second. Only movement
// across the ground is followed. A speed of zero, or a fast one, leaves the aim on the target.
inline Point Lead(const Point& at, double vx, double vy, const Point& from, double shotSpeed) {
    if (!(shotSpeed > 0) || shotSpeed >= kSlowShot) return at;
    Point aim = at;
    for (int i = 0; i < 4; ++i) {  // the flight to where it will be, not to where it is
        const double seconds = std::min(std::hypot(aim.x - from.x, aim.y - from.y, aim.z - from.z) / shotSpeed, kLongestLead);
        aim = {at.x + vx * seconds, at.y + vy * seconds, at.z};
    }
    return aim;
}

// The target area is a circle in the middle of the screen; only what shows inside it can be locked. How far a place
// is from the middle, as a share of the way to a corner: x and y are shares of the screen's width and height, and
// aspect is width over height. Off the screen altogether is nowhere near.
inline constexpr double kOffScreen = 10.0;
inline double AreaOff(double x, double y, double aspect) {
    if (!(x >= 0 && x <= 1 && y >= 0 && y <= 1)) return kOffScreen;
    return std::hypot((x - 0.5) * aspect, y - 0.5) / (0.5 * std::hypot(aspect, 1.0));
}
// The circle's radius as a share of the screen's width, to draw it by.
inline double AreaRadius(double size, double aspect) { return size * 0.5 * std::hypot(1.0, 1.0 / aspect); }

// The candidate inside the area nearest its middle; distance only breaks near ties.
inline std::optional<std::uint32_t> PickInitial(std::span<const Candidate> candidates, double area,
                                                double maxDistance) {
    std::optional<std::uint32_t> best;
    double bestScore = 0;
    for (const auto& c : candidates) {
        if (c.off > area || c.distance > maxDistance) continue;
        const double score = c.off / area + 0.25 * c.distance / maxDistance;
        if (!best || score < bestScore) { best = c.id; bestScore = score; }
    }
    return best;
}

// The next candidate to the right (direction > 0) or left of the current one, seen from the camera.
inline std::optional<std::uint32_t> PickSwitch(std::span<const Candidate> candidates, std::uint32_t current,
                                               int direction) {
    const auto held = std::find_if(candidates.begin(), candidates.end(), [&](const auto& c) { return c.id == current; });
    if (held == candidates.end() || direction == 0) return std::nullopt;
    std::optional<std::uint32_t> best;
    double bestScore = 0;
    for (const auto& c : candidates) {
        const double side = Wrap(c.at.yaw - held->at.yaw) * (direction > 0 ? 1.0 : -1.0);
        if (c.id == current || side <= 0) continue;
        const double score = side + 0.5 * std::abs(c.at.pitch - held->at.pitch);
        if (!best || score < bestScore) { best = c.id; bestScore = score; }
    }
    return best;
}

// Turns the player's own sideways look input into "switch left" (-1) or "switch right" (+1).
class Flick {
public:
    int Feed(double yaw, double dt) {
        cooldown_ = std::max(0.0, cooldown_ - dt);
        total_ = total_ * std::exp(-dt * 8.0) + yaw;
        if (cooldown_ > 0 || std::abs(total_) < kThreshold) return 0;
        const int direction = total_ > 0 ? 1 : -1;
        total_ = 0;
        cooldown_ = kCooldown;
        return direction;
    }
    void Reset() { total_ = 0; cooldown_ = 0; }
    static constexpr double kThreshold = 0.07;  // about 4 degrees
    static constexpr double kCooldown = 0.3;    // seconds

private:
    double total_ = 0, cooldown_ = 0;
};

// A thumbstick's sideways position (-1..1) into switches: one per push, repeating while it stays pushed.
class StickFlick {
public:
    int Feed(double x, double dt) {
        wait_ = std::max(0.0, wait_ - dt);
        if (std::abs(x) < kRelease) { ready_ = true; return 0; }
        if (std::abs(x) < kPush || (!ready_ && wait_ > 0)) return 0;
        ready_ = false;
        wait_ = kRepeat;
        return x > 0 ? 1 : -1;
    }
    static constexpr double kRelease = 0.3, kPush = 0.6;
    static constexpr double kRepeat = 0.45;  // seconds

private:
    bool ready_ = true;
    double wait_ = 0;
};

// Picking a body part while a target is held. The arms are the one seen on that side of the screen.
enum class Zone { Torso, Head, Legs, LeftArm, RightArm };
enum class Push { None, Up, Down, Left, Right };

// One step from where the aim is; pushing back the way you came returns to the torso.
inline Zone Step(Zone from, Push push) {
    switch (push) {
        case Push::Up: return from == Zone::Legs ? Zone::Torso : Zone::Head;
        case Push::Down: return from == Zone::Head ? Zone::Torso : Zone::Legs;
        case Push::Left: return from == Zone::RightArm ? Zone::Torso : Zone::LeftArm;
        case Push::Right: return from == Zone::LeftArm ? Zone::Torso : Zone::RightArm;
        default: return from;
    }
}

// A thumbstick into single steps: one per push, and the stick has to come back before the next.
class PartFlick {
public:
    Push Feed(double x, double y) {
        const double reach = std::hypot(x, y);
        if (reach < StickFlick::kRelease) { ready_ = true; return Push::None; }
        if (reach < StickFlick::kPush || !ready_) return Push::None;
        ready_ = false;
        if (std::abs(y) >= std::abs(x)) return y > 0 ? Push::Up : Push::Down;
        return x > 0 ? Push::Right : Push::Left;
    }

private:
    bool ready_ = true;
};

// The controller buttons the player can give the lock. Aim is whatever the game aims with.
enum class PadButton { Aim, LeftBumper, LeftStick, RightStick, Up, Down, Left, Right };

// The button's bit in XInput's button mask; none for Aim.
inline unsigned Mask(PadButton button) {
    switch (button) {
        case PadButton::LeftBumper: return 0x0100;
        case PadButton::LeftStick: return 0x0040;
        case PadButton::RightStick: return 0x0080;
        case PadButton::Up: return 0x0001;
        case PadButton::Down: return 0x0002;
        case PadButton::Left: return 0x0004;
        case PadButton::Right: return 0x0008;
        default: return 0;
    }
}

struct Binds {
    PadButton lock = PadButton::Aim, hold = PadButton::LeftStick, swap = PadButton::Right, lean = PadButton::LeftBumper;
};

// From the four menu choices (only the first list has Aim). One button cannot do two jobs: lock, then lean, then
// holding, then swapping each take what was asked, or their usual button, or the next one free.
inline Binds ResolveBinds(int lock, int hold, int swap, int lean = 0) {
    Binds b;
    b.lock = static_cast<PadButton>(std::clamp(lock, 0, 7));
    unsigned taken = 1u << static_cast<int>(b.lock);
    const auto pick = [&](int choice, PadButton usual) {
        const auto free = [&](PadButton p) { return (taken & (1u << static_cast<int>(p))) == 0; };
        auto p = static_cast<PadButton>(std::clamp(choice, 0, 6) + 1);
        if (!free(p)) p = usual;
        for (int i = 1; !free(p) && i <= 7; ++i) p = static_cast<PadButton>(i);
        taken |= 1u << static_cast<int>(p);
        return p;
    };
    b.lean = pick(lean, PadButton::LeftBumper);
    b.hold = pick(hold, PadButton::LeftStick);
    b.swap = pick(swap, PadButton::Right);
    return b;
}

// Share of the remaining angle to close this frame; the same feel at any frame rate.
inline double Ease(double speed, double dt) { return 1.0 - std::exp(-speed * std::max(0.0, dt)); }

// Closing a share of the gap each frame leaves the camera trailing anything that keeps moving, by how fast it moves
// over how fast the camera turns. This is how much the aim has to turn this frame just to stay with it, to be added
// on top. It is worked from where the camera is now, so that the camera's own swinging round does not count.
struct KeepUp {
    static constexpr double kSmooth = 12.0, kMost = 4.0;  // radians a second; faster than this is a jump, not a movement
    std::uint32_t id = 0;
    Point was, stood;
    Angles rate;
    Angles Step(std::uint32_t target, const Point& eye, const Point& at, const Point& player, double dt) {
        if (target != id || !(dt > 0)) {
            id = target;
            was = at;
            stood = player;
            rate = {};
            return {};
        }
        const Point before{eye.x - (player.x - stood.x), eye.y - (player.y - stood.y), eye.z - (player.z - stood.z)};
        const Angles now = AnglesTo(eye, at), then = AnglesTo(before, was);
        was = at;
        stood = player;
        Angles seen{Wrap(now.yaw - then.yaw) / dt, (now.pitch - then.pitch) / dt};
        if (std::hypot(seen.yaw, seen.pitch) > kMost) seen = {};
        const double share = 1.0 - std::exp(-kSmooth * dt);
        rate.yaw += (seen.yaw - rate.yaw) * share;
        rate.pitch += (seen.pitch - rate.pitch) * share;
        return {rate.yaw * dt, rate.pitch * dt};
    }
};

// The game's own points sit low for aiming: a person's "torso" is at the hips and the "head" bone is where the skull
// meets the neck. Both are only moved for something standing upright, not a dog or a bloatfly.
inline bool Upright(const Point& torso, const Point& head) {
    return head.z - torso.z > 15.0 && head.z - torso.z > 0.5 * std::hypot(head.x - torso.x, head.y - torso.y);
}

// The chest: four fifths of the way from the feet to the head bone, never lower than the game's torso point.
inline Point Chest(const Point& torso, const Point& head, double feet) {
    if (!Upright(torso, head)) return torso;
    const double up = std::clamp((feet + 0.8 * (head.z - feet) - torso.z) / (head.z - torso.z), 0.0, 0.75);
    return {torso.x + (head.x - torso.x) * up, torso.y + (head.y - torso.y) * up, torso.z + (head.z - torso.z) * up};
}

inline constexpr double kHeadLift = 8.0;  // from the head bone up to the middle of the head

// Which shoulder the camera looks over. The other shoulder is the same view from the mirrored spot: the camera moves
// straight across by twice the distance it sits to one side, and keeps facing the same way.
class Shoulder {
public:
    static constexpr double kCentred = 10.0, kAssumed = 30.0, kFarthest = 80.0, kGlide = 10.0;

    void Toggle() { swapped_ = !swapped_; }
    void Step(double dt) {
        amount_ += ((swapped_ ? 1.0 : 0.0) - amount_) * Ease(kGlide, dt);
        if (!swapped_ && amount_ < 0.001) amount_ = 0;
    }
    // `side` is how far the game has put the camera to the right of the player. Returns how far to move it.
    double Shift(double side) const {
        const double across = std::abs(side) < kCentred ? kAssumed : std::clamp(side, -kFarthest, kFarthest);
        return -2.0 * across * amount_;
    }
    bool Swapped() const { return swapped_; }

private:
    bool swapped_ = false;
    double amount_ = 0;
};

// How long it takes to notice something and snap to it: 1.5 s at Perception 1, 1 s at 5, 0.5 s from 9 up.
// Each rank of the right perk takes a further 6% off.
inline double SnapSeconds(double perception, int perkRank = 0) {
    return std::clamp(1.5 - (perception - 1.0) * 0.125, 0.5, 1.5) * (1.0 - 0.06 * std::clamp(perkRank, 0, 5));
}

// Times how long each thing has been in view, aiming or not, so a lock is only held back for what is new.
// Something that drops out of view is remembered for a few seconds.
class Notice {
public:
    void Look(std::span<const std::uint32_t> inView, double dt) {
        for (auto& [id, seen] : seen_) seen.away += dt;
        for (const auto id : inView) {
            const auto [it, added] = seen_.try_emplace(id);
            if (!added) it->second.time += dt;
            it->second.away = 0;
        }
        std::erase_if(seen_, [](const auto& entry) { return entry.second.away > kRemember; });
    }
    bool Ready(std::uint32_t id, double needed) const {
        const auto it = seen_.find(id);
        return it != seen_.end() && it->second.time >= needed;
    }
    void Clear() { seen_.clear(); }
    static constexpr double kRemember = 3.0;  // seconds

private:
    struct Seen { double time = 0, away = 0; };
    std::map<std::uint32_t, Seen> seen_;
};

// Where the cross hair would be had there been no lock: moved off the target by the player's own aiming, and back on
// to it when let be. Once it is further off than the target area reaches, the lock is dropped.
struct Wander {
    static constexpr double kSpeed = 1.2;      // radians a second with the stick hard over
    static constexpr double kFlickTime = 0.15;  // a push shorter than this is a flick, to switch with
    static constexpr double kReturn = 6.0;
    double yaw = 0, pitch = 0, pushing = 0;
    // The stick is -1 to 1; the mouse is how far it turned the view, in radians. Gives how far off the target it is.
    double Feed(double stickX, double stickY, double mouseYaw, double mousePitch, double dt) {
        if (std::hypot(stickX, stickY) >= StickFlick::kRelease) {
            pushing += dt;
            if (pushing > kFlickTime) {
                yaw += stickX * kSpeed * dt;
                pitch -= stickY * kSpeed * dt;
            }
        } else {
            pushing = 0;
            if (std::abs(mouseYaw) + std::abs(mousePitch) > 0.001) {
                yaw += mouseYaw;
                pitch += mousePitch;
            } else {
                const double left = std::exp(-kReturn * dt);
                yaw *= left;
                pitch *= left;
            }
        }
        return std::hypot(yaw, pitch);
    }
};

// In the half of the world the view faces, measured from the character rather than the camera, which sits behind them.
inline bool InFront(const Point& character, const Point& target, double viewYaw) {
    return (target.x - character.x) * std::sin(viewYaw) + (target.y - character.y) * std::cos(viewYaw) > 0;
}

}
