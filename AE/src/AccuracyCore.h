#pragma once
// How likely one locked shot is to hit, and the spread that makes it so. No game types, so it is tested on its own.
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string_view>

namespace Scintilla::Accuracy {

struct Conditions {
    std::string_view type = "rifle";  // the HUD's weapon type
    double meters = 25;
    double targetSpeed = 0, playerSpeed = 0;  // metres a second
    double aimSeconds = 0;
    bool crouched = false;
    int perkRank = 0;        // of the perk that covers this weapon
    double perception = 5;
    int level = 1;
    double sightedCone = 0;  // the gun's own spread down the sights, degrees; 0 if unknown
};

struct Band { const char* name; double chance; };

// The distances are the same for every gun; what each is worth differs. These are the chances before stillness,
// crouching, time, level and perks, at 3, 8, 18, 38 and 70 m, sliding smoothly between.
inline Band RangeBand(std::string_view type, double meters) {
    constexpr std::array<double, 5> at{3, 8, 18, 38, 70};
    std::array<double, 5> row{0.30, 0.35, 0.35, 0.28, 0.18};  // rifle
    if (type == "shotgun") row = {0.65, 0.45, 0.20, 0.10, 0.05};
    else if (type == "pistol") row = {0.50, 0.40, 0.28, 0.16, 0.08};
    else if (type == "automatic") row = {0.45, 0.40, 0.30, 0.18, 0.09};
    else if (type == "heavy") row = {0.35, 0.35, 0.30, 0.22, 0.12};
    else if (type == "launcher") row = {0.25, 0.35, 0.35, 0.25, 0.15};
    else if (type == "marksman") row = {0.12, 0.20, 0.30, 0.40, 0.38};  // anything scoped
    double chance = meters <= at.front() ? row.front() : row.back();
    for (std::size_t i = 1; i < at.size(); ++i)
        if (meters >= at[i - 1] && meters <= at[i])
            chance = row[i - 1] + (row[i] - row[i - 1]) * (meters - at[i - 1]) / (at[i] - at[i - 1]);
    const char* name = meters < 5 ? "very close" : meters < 12 ? "close" : meters < 28 ? "medium"
        : meters < 55 ? "long" : "very long";
    return {name, chance};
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
    double p = band.chance * Movement(c.targetSpeed) * Movement(c.playerSpeed) * AimTime(c.aimSeconds, c.perkRank);
    if (c.crouched) p *= 1.25;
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
