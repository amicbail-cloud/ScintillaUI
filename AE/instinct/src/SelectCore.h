#pragma once
// Which nearby thing to offer for activation in third person, when the crosshair is not on one itself. Plain logic.
#include <cmath>
#include <cstdint>
#include <numbers>
#include <span>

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

}
