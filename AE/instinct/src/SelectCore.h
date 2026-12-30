#pragma once
// Which nearby thing to offer for activation in third person, when the crosshair is not on one itself. Plain logic.
#include <cmath>
#include <cstdint>
#include <numbers>
#include <algorithm>
#include <iterator>
#include <span>
#include <vector>

namespace Scintilla::Select {

inline constexpr double kReach = 170.0;           // game units from the character, about 2.4 m
inline constexpr double kCone = 0.9;              // radians either side of where the camera looks
inline constexpr double kKeep = 0.25;             // how much better another has to be to take over
inline constexpr double kBehind = -0.2;           // cosine: a little past the shoulder still counts

struct Candidate {
    std::uint32_t id = 0;
    double off = 0;       // radians between the camera's heading and the way from the character to the thing
    double distance = 0;  // from the character
    double penalty = 0;   // furniture and the like give way to things that are picked up
    double side = 0;      // radians from the camera's heading, to the right positive
};

inline double Score(const Candidate& c) { return c.off / kCone + c.distance / kReach + c.penalty; }

// The lowest score in reach and in view; 0 for none. What is already offered is held on to. `nearest`, after a pickup,
// takes the closest thing all round instead, wherever the camera looks.
inline std::uint32_t Pick(std::span<const Candidate> candidates, std::uint32_t current, bool nearest = false) {
    std::uint32_t best = 0;
    double bestScore = 0;
    for (const auto& c : candidates) {
        if (c.distance > kReach || (!nearest && c.off > kCone)) continue;
        const double score = nearest ? c.distance / kReach + c.penalty : Score(c) - (c.id == current ? kKeep : 0.0);
        if (!best || score < bestScore) { best = c.id; bestScore = score; }
    }
    return best;
}

// The things in reach and in view, left to right, for stepping between them with a button.
inline std::vector<std::uint32_t> InView(std::span<const Candidate> candidates) {
    std::vector<const Candidate*> close;
    for (const auto& c : candidates)
        if (c.distance <= kReach && c.off <= kCone) close.push_back(&c);
    std::sort(close.begin(), close.end(), [](const Candidate* a, const Candidate* b) {
        if (a->side != b->side) return a->side < b->side;
        if (a->distance != b->distance) return a->distance < b->distance;
        return a->id < b->id;
    });
    std::vector<std::uint32_t> ids;
    for (const auto* c : close) ids.push_back(c->id);
    return ids;
}

// The one after `current`, going round; the first when `current` is not there.
inline std::uint32_t After(std::span<const std::uint32_t> order, std::uint32_t current) {
    if (order.empty()) return 0;
    for (std::size_t i = 0; i < order.size(); ++i)
        if (order[i] == current) return order[(i + 1) % order.size()];
    return order.front();
}

inline constexpr double kPinStep = 50.0;   // game units walked that drop it
inline constexpr double kPinLook = 0.35;  // radians of camera turn that drops a choice stepped to by hand

// A choice made with the button is kept until the player looks well away or walks off.
struct Pin {
    std::uint32_t id = 0;
    double heading = 0, x = 0, y = 0;
    void Set(std::uint32_t chosen, double camera, double px, double py) { id = chosen; heading = camera; x = px; y = py; }
    void Step(double camera, double px, double py) {
        if (id && (std::abs(std::remainder(camera - heading, 2.0 * std::numbers::pi)) > kPinLook ||
                std::hypot(px - x, py - y) > kPinStep))
            id = 0;
    }
};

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
