#pragma once
// Target picking and camera maths for lock-on. No game types, so it is tested on its own.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>
#include <span>

namespace Scintilla::LockOn {

struct Point { double x = 0, y = 0, z = 0; };
// Radians. yaw grows clockwise from +y (the game's heading), pitch grows downwards.
struct Angles { double yaw = 0, pitch = 0; };
struct Candidate { std::uint32_t id = 0; Angles at; double distance = 0; };

inline double Wrap(double radians) { return std::remainder(radians, 2.0 * std::numbers::pi); }

inline Angles AnglesTo(const Point& from, const Point& to) {
    const double dx = to.x - from.x, dy = to.y - from.y, dz = to.z - from.z;
    return {std::atan2(dx, dy), -std::atan2(dz, std::hypot(dx, dy))};
}

inline double AngleBetween(const Angles& a, const Angles& b) {
    return std::hypot(Wrap(a.yaw - b.yaw), a.pitch - b.pitch);
}

// The candidate nearest the middle of the screen, inside the cone; distance only breaks near ties.
inline std::optional<std::uint32_t> PickInitial(std::span<const Candidate> candidates, const Angles& camera,
                                                double cone, double maxDistance) {
    std::optional<std::uint32_t> best;
    double bestScore = 0;
    for (const auto& c : candidates) {
        const double off = AngleBetween(c.at, camera);
        if (off > cone || c.distance > maxDistance) continue;
        const double score = off / cone + 0.25 * c.distance / maxDistance;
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

// How long it takes to notice something and snap to it: 1.5 s at Perception 1, 1 s at 5, 0.5 s from 9 up.
// Each rank of the right perk takes a further 6% off.
inline double SnapSeconds(double perception, int perkRank = 0) {
    return std::clamp(1.5 - (perception - 1.0) * 0.125, 0.5, 1.5) * (1.0 - 0.06 * std::clamp(perkRank, 0, 5));
}

// Holds back a new lock until the same target has stayed picked for long enough. One just locked is already noticed.
class Notice {
public:
    void Pass(double dt) { waited_ += dt; since_ += dt; }
    void Held(std::uint32_t id) { last_ = id; since_ = 0; }
    void Lose() { pending_ = 0; }
    bool Ready(std::uint32_t id, double needed) {
        if (id == last_ && since_ < kRemember) return true;
        if (id != pending_) { pending_ = id; waited_ = 0; }
        return waited_ >= needed;
    }
    static constexpr double kRemember = 3.0;  // seconds

private:
    std::uint32_t pending_ = 0, last_ = 0;
    double waited_ = 0, since_ = 0;
};

// Share of the remaining angle to close this frame; the same feel at any frame rate.
inline double Ease(double speed, double dt) { return 1.0 - std::exp(-speed * std::max(0.0, dt)); }

}
