#pragma once
// Which nearby thing to offer for activation in third person, when the crosshair is not on one itself. Plain logic.
#include <cmath>
#include <cstdint>
#include <numbers>
#include <algorithm>
#include <iterator>
#include <span>
#include <utility>
#include <vector>

namespace Scintilla::Select {

// The ranking follows the behaviour of Skyrim's Better Third Person Selection (Shrimperator): the player aims roughly,
// and what is nearest the middle of the screen, up and down counted, comes first, then what is nearest the character.
// Written afresh here; the weights are the ones it ships with.
inline constexpr double kReach = 200.0;       // game units from the middle of the character, about 2.9 m
inline constexpr double kCone = 0.505;        // radians between the middle of the screen and the thing
inline constexpr double kAngleWeight = 5.0;   // against 1 for distance
inline constexpr double kValueWeight = 0.5, kCoinWeight = 0.2, kCrosshairBonus = 0.1;
inline constexpr double kMostValue = 200.0;   // worth this much or more counts the same
inline constexpr double kKeep = 0.1;          // what is already offered wins a near tie
inline constexpr double kHiddenWeight = 1.0;  // wholly out of the camera's view, against 1 for being at full reach

struct Candidate {
    std::uint32_t id = 0;
    double off = 0;       // radians between the middle of the screen and the nearest part of the thing
    double distance = 0;  // from the middle of the character to its nearest part
    double penalty = 0;   // by kind, a key before a door
    double value = 0;     // in caps
    bool coins = false;
    bool crosshair = false;  // the game's own ray is on it, so it counts even from well off
    double hidden = 0;       // how much of it the camera cannot see, 0 to 1
};

// The distance between the two directions as arrows of length one, which is what the angle is weighed by.
inline double Chord(double angle) { return 2.0 * std::sin(angle / 2.0); }

inline double Score(const Candidate& c, double cone = kCone) {
    return c.distance / kReach + Chord(c.off) / Chord(cone) * kAngleWeight + c.penalty +
        (c.coins ? 0.0 : kCoinWeight) + kValueWeight * (1.0 - std::clamp(c.value, 0.0, kMostValue) / kMostValue) -
        (c.crosshair ? kCrosshairBonus : 0.0) + kHiddenWeight * std::clamp(c.hidden, 0.0, 1.0);
}

inline bool Within(const Candidate& c, double cone) { return c.crosshair || (c.distance <= kReach && c.off <= cone); }

// The lowest score in reach and in view; 0 for none. `nearest`, after a pickup, takes the closest thing all round
// instead, wherever the camera looks.
inline std::uint32_t Pick(std::span<const Candidate> candidates, std::uint32_t current, bool nearest = false,
    double cone = kCone) {
    std::uint32_t best = 0;
    double bestScore = 0;
    for (const auto& c : candidates) {
        if (nearest ? c.distance > kReach : !Within(c, cone)) continue;
        const double score = nearest ? c.distance / kReach + c.penalty + kHiddenWeight * 0.5 * c.hidden
                                     : Score(c, cone) - (c.id == current ? kKeep : 0.0);
        if (!best || score < bestScore) { best = c.id; bestScore = score; }
    }
    return best;
}

// The things in reach and in view, best first, for stepping between them with a button.
inline std::vector<std::uint32_t> InView(std::span<const Candidate> candidates, double cone = kCone) {
    std::vector<std::pair<double, std::uint32_t>> close;
    for (const auto& c : candidates)
        if (Within(c, cone)) close.emplace_back(Score(c, cone), c.id);
    std::sort(close.begin(), close.end());
    std::vector<std::uint32_t> ids;
    for (const auto& c : close) ids.push_back(c.second);
    return ids;
}

// The one after `current`, going round; the first when `current` is not there.
inline std::uint32_t After(std::span<const std::uint32_t> order, std::uint32_t current) {
    if (order.empty()) return 0;
    for (std::size_t i = 0; i < order.size(); ++i)
        if (order[i] == current) return order[(i + 1) % order.size()];
    return order.front();
}

inline constexpr double kLookMoved = 0.05;   // radians the camera has to turn to count as the player looking
inline constexpr double kStepMoved = 25.0;   // game units walked
inline constexpr double kStickMoved = 0.25;  // of a stick's travel

// Picking things up one after another: once one is taken the next closest is offered, until the player looks or
// moves somewhere else.
struct Gather {
    bool on = false;
    double heading = 0, x = 0, y = 0;
    void Taken(double camera, double px, double py) { on = true; heading = camera; x = px; y = py; }
    void Step(double camera, double px, double py, double stick) {
        if (on && (stick > kStickMoved || std::abs(std::remainder(camera - heading, 2.0 * std::numbers::pi)) > kLookMoved ||
                std::hypot(px - x, py - y) > kStepMoved))
            on = false;
    }
};

// Circles over the things that can be used: faint far off, plainer the closer the character comes.
inline constexpr double kMarkRange = 1050.0;  // game units, about 15 m
inline constexpr std::size_t kMarkMost = 40;  // the nearest ones, so a junk yard does not fill the screen

inline double MarkOpacity(double distance) {
    struct Point { double at, solid; };
    constexpr Point curve[]{{105, 0.75}, {210, 0.50}, {840, 0.15}, {kMarkRange, 0.0}};  // 1.5, 3, 12 and 15 m
    if (distance <= curve[0].at) return curve[0].solid;
    for (std::size_t i = 1; i < std::size(curve); ++i)
        if (distance <= curve[i].at) {
            const auto& a = curve[i - 1];
            const auto& b = curve[i];
            return a.solid + (b.solid - a.solid) * (distance - a.at) / (b.at - a.at);
        }
    return 0.0;
}

// The frame round the chosen thing: the corners of its box as they fall on the screen, taken up into their outline
// and pushed out a little so it does not sit on the thing.
using Point2 = std::pair<double, double>;
inline std::vector<Point2> Hull(std::vector<Point2> points) {
    std::sort(points.begin(), points.end());
    points.erase(std::unique(points.begin(), points.end()), points.end());
    if (points.size() < 3) return {};
    const auto turn = [](const Point2& o, const Point2& a, const Point2& b) {
        return (a.first - o.first) * (b.second - o.second) - (a.second - o.second) * (b.first - o.first);
    };
    std::vector<Point2> out(points.size() * 2);
    std::size_t n = 0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        while (n >= 2 && turn(out[n - 2], out[n - 1], points[i]) <= 0) --n;
        out[n++] = points[i];
    }
    for (std::size_t i = points.size() - 1, low = n + 1; i-- > 0;) {
        while (n >= low && turn(out[n - 2], out[n - 1], points[i]) <= 0) --n;
        out[n++] = points[i];
    }
    out.resize(n ? n - 1 : 0);
    if (out.size() < 3) return {};
    return out;
}
inline std::vector<Point2> Padded(std::vector<Point2> outline, double by) {
    if (outline.empty()) return outline;
    double x = 0, y = 0;
    for (const auto& p : outline) { x += p.first; y += p.second; }
    x /= static_cast<double>(outline.size());
    y /= static_cast<double>(outline.size());
    for (auto& p : outline) {
        const double dx = p.first - x, dy = p.second - y, length = std::hypot(dx, dy);
        if (length > 1e-6) { p.first += dx / length * by; p.second += dy / length * by; }
    }
    return outline;
}

// Whether a marked thing is in sight. Nothing shows before it has been checked, and one blocked check does not take
// away a thing that was seen: a line grazing an edge would otherwise make it blink.
struct Sighting {
    bool shown = false;
    int blocked = 0;
    void Checked(bool clear) {
        if (clear) { shown = true; blocked = 0; }
        else if (++blocked >= 2) shown = false;
    }
};

}
