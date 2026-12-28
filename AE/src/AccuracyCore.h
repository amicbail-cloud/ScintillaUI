#pragma once
// How likely one locked shot is to hit, and the spread that makes it so. No game types, so it is tested on its own.
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string_view>

namespace Scintilla::Accuracy {

constexpr double kBase = 0.50;  // still target at medium range, standing still, fresh aim, average gun, no skill

struct Conditions {
    std::string_view type = "rifle";  // the HUD's weapon type
    double meters = 25;
    double targetSpeed = 0, playerSpeed = 0;  // metres a second
    double aimSeconds = 0;
    bool crouched = false, scoped = false;
    int perkRank = 0;        // of the perk that covers this weapon
    double perception = 5;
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

inline Band RangeBand(std::string_view type, double meters) {
    const double share = meters / MediumMeters(type);
    if (share < 0.3) return {"very close", 1.7};
    if (share < 0.6) return {"close", 1.35};
    if (share < 1.5) return {"medium", 1.0};
    if (share < 2.5) return {"long", 0.6};
    return {"very long", 0.35};
}

// 1.15 when still, falling to 0.7 at a run.
inline double Movement(double speed) { return 1.15 - 0.45 * std::clamp((speed - 0.3) / 3.2, 0.0, 1.0); }
inline double AimTime(double seconds) { return 1.0 + 0.4 * std::clamp(seconds / 3.0, 0.0, 1.0); }
inline double Quality(double sightedCone) {
    return sightedCone > 0 ? std::clamp(std::sqrt(0.6 / sightedCone), 0.75, 1.3) : 1.0;
}

inline double HitChance(const Conditions& c) {
    const Band band = RangeBand(c.type, c.meters);
    double p = kBase * band.factor * Movement(c.targetSpeed) * Movement(c.playerSpeed) * AimTime(c.aimSeconds);
    if (c.crouched) p *= 1.25;
    if (c.scoped) p *= band.factor < 1.0 ? 1.3 : band.factor > 1.5 ? 0.8 : 1.0;
    p *= 1.0 + 0.1 * std::clamp(c.perkRank, 0, 5);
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
