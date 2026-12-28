#pragma once
// How likely one locked shot is to hit, and the spread that makes it so. No game types, so it is tested on its own.
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string_view>
#include <utility>

namespace Scintilla::Accuracy {

constexpr double kBase = 0.30;  // medium range before stillness, crouching, time, level and perks

struct Conditions {
    std::string_view type = "rifle";  // the HUD's weapon type
    double meters = 25;
    double targetSpeed = 0, playerSpeed = 0;  // metres a second
    double aimSeconds = 0;
    bool crouched = false, scoped = false;
    int perkRank = 0;        // of the perk that covers this weapon
    double perception = 5;
    int level = 1;
    double sightedCone = 0;  // the gun's own spread down the sights, degrees; 0 if unknown
};

struct Band { const char* name; double factor; };

// Range is judged against the gun: 20 m is long for a shotgun and close for a sniper rifle.
inline double MediumMeters(std::string_view type) {
    if (type == "shotgun") return 8;
    if (type == "pistol") return 15;
    if (type == "automatic") return 18;
    if (type == "heavy") return 20;
    if (type == "marksman") return 45;
    return 25;
}

// The factor slides with distance; the name is only for the screen.
inline Band RangeBand(std::string_view type, double meters) {
    const double share = meters / MediumMeters(type);
    constexpr std::array<std::pair<double, double>, 5> curve{{{0.15, 1.7}, {0.45, 1.35}, {1.0, 1.0}, {2.0, 0.6}, {3.5, 0.35}}};
    double factor = share <= curve.front().first ? curve.front().second : curve.back().second;
    for (std::size_t i = 1; i < curve.size(); ++i) {
        const auto [near, high] = curve[i - 1];
        const auto [far, low] = curve[i];
        if (share >= near && share <= far) factor = high + (low - high) * (share - near) / (far - near);
    }
    const char* name = share < 0.3 ? "very close" : share < 0.6 ? "close" : share < 1.5 ? "medium"
        : share < 2.5 ? "long" : "very long";
    return {name, factor};
}

// A scope pays off past medium range and gets in the way up close.
inline double Scope(std::string_view type, double meters) {
    const double share = meters / MediumMeters(type);
    if (share < 0.6) return 0.8 + 0.2 * std::clamp((share - 0.15) / 0.45, 0.0, 1.0);
    return 1.0 + 0.3 * std::clamp(share - 1.0, 0.0, 1.0);
}

// Each rank of the right perk settles the aim sooner.
inline double SettleSeconds(int perkRank) { return 3.0 - 0.3 * std::clamp(perkRank, 0, 5); }

// 1.15 when still, falling to 0.7 at a run.
inline double Movement(double speed) { return 1.15 - 0.45 * std::clamp((speed - 0.3) / 3.2, 0.0, 1.0); }
inline double AimTime(double seconds, int perkRank) { return 1.0 + 0.6 * std::clamp(seconds / SettleSeconds(perkRank), 0.0, 1.0); }
inline double Quality(double sightedCone) {
    return sightedCone > 0 ? std::clamp(std::sqrt(0.6 / sightedCone), 0.75, 1.3) : 1.0;
}

inline double HitChance(const Conditions& c) {
    const Band band = RangeBand(c.type, c.meters);
    double p = kBase * band.factor * Movement(c.targetSpeed) * Movement(c.playerSpeed) * AimTime(c.aimSeconds, c.perkRank);
    if (c.crouched) p *= 1.25;
    if (c.scoped) p *= Scope(c.type, c.meters);
    p *= 1.0 + 0.15 * std::clamp(c.perkRank, 0, 5);
    p *= 1.0 + 0.01 * std::clamp(c.level - 1, 0, 50);
    p *= 1.0 + 0.03 * (std::clamp(c.perception, 1.0, 15.0) - 5.0);
    p *= Quality(c.sightedCone);
    return std::clamp(p, 0.05, 1.0);
}

// Shots spread evenly over a circle of this radius hit a target of radius `target` with probability `chance`.
inline double SpreadRadius(double chance, double target) { return target / std::sqrt(std::clamp(chance, 0.01, 1.0)); }
inline double ConeDegrees(double radius, double distance) {
    return std::atan2(radius, std::max(distance, 1.0)) * 180.0 / std::numbers::pi;
}

}
