#pragma once
// What the character glances at in passing, in the "curious" head tracking mode. Plain logic, no game types.
#include <algorithm>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace Scintilla::Head {

enum class Kind { Body = 0, Creature = 1, Weapon = 2, Caps = 3 };  // in order of interest

struct Sight {
    std::uint32_t id = 0;
    Kind kind = Kind::Caps;
    double distance = 0;
    double off = 0;  // radians between where the body faces and the thing
};

inline constexpr double kNotice = 350.0;  // game units, about 5 m
inline constexpr double kSide = 1.75;     // further round than this has been walked past
inline constexpr double kLongest = 4.0;   // seconds on one thing before losing interest
inline constexpr double kBored = 30.0;    // seconds before it is worth another look

class Glance {
public:
    // The thing to look at now, or 0.
    std::uint32_t Step(std::span<const Sight> seen, double dt) {
        for (auto& [id, left] : bored_) left -= dt;
        std::erase_if(bored_, [](const auto& b) { return b.second <= 0; });
        const Sight* best = nullptr;
        const Sight* held = nullptr;
        for (const auto& s : seen) {
            if (s.distance > kNotice || s.off > kSide) continue;
            if (std::any_of(bored_.begin(), bored_.end(), [&](const auto& b) { return b.first == s.id; })) continue;
            if (s.id == id_) held = &s;
            if (!best || std::pair(s.kind, s.distance) < std::pair(best->kind, best->distance)) best = &s;
        }
        // Stays on what it has unless something of a more interesting kind turns up.
        if (held && best && best->kind >= held->kind) best = held;
        const std::uint32_t next = best ? best->id : 0;
        time_ = next && next == id_ ? time_ + dt : 0;
        id_ = next;
        if (id_ && time_ > kLongest) {
            bored_.emplace_back(id_, kBored);
            id_ = 0;
        }
        return id_;
    }
    void Reset() { id_ = 0; time_ = 0; bored_.clear(); }

private:
    std::uint32_t id_ = 0;
    double time_ = 0;
    std::vector<std::pair<std::uint32_t, double>> bored_;
};

}
