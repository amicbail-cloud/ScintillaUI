#pragma once
// A locked shot leaves the gun somewhere inside a cone. The cone depends on the gun, how you are shooting and your
// skill, not on the target; the chance to hit is how much of the circle, at the target, the target covers.
// No game types, so it is tested on its own.
#include <algorithm>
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

// The name shown beside the chance.
inline const char* RangeName(double meters) {
    return meters < 5 ? "very close" : meters < 12 ? "close" : meters < 28 ? "medium" : meters < 55 ? "long" : "very long";
}

// The cone, as degrees either side of the aim, for a new character on their feet with a plain gun of each kind.
inline double BaseDegrees(std::string_view type) {
    if (type == "shotgun") return 4.5;
    if (type == "pistol") return 2.6;
    if (type == "automatic" || type == "heavy") return 3.0;
    if (type == "marksman") return 1.2;  // anything scoped
    return 2.0;                          // rifles and launchers
}

// How the gun's kind opens the cone at this distance: most spread past their reach, a scope wobbles up close.
inline double RangeWiden(std::string_view type, double meters) {
    if (type == "marksman") return 1.0 + 4.0 * std::clamp((18.0 - meters) / 15.0, 0.0, 1.0);
    double reach = 35, rate = 0.15;
    if (type == "shotgun") { reach = 8; rate = 0.5; }
    else if (type == "pistol") { reach = 15; rate = 0.25; }
    else if (type == "automatic") { reach = 18; rate = 0.25; }
    else if (type == "heavy") { reach = 20; rate = 0.2; }
    else if (type == "launcher") { reach = 25; rate = 0.2; }
    return 1.0 + rate * std::max(0.0, meters / reach - 1.0);
}

// Each rank of the right perk settles the aim sooner.
inline double SettleSeconds(int perkRank) { return 3.0 - 0.3 * std::clamp(perkRank, 0, 5); }

// 1.15 when still, falling to 0.7 at a run.
inline double Movement(double speed) { return 1.15 - 0.45 * std::clamp((speed - 0.3) / 3.2, 0.0, 1.0); }
inline double AimTime(double seconds, int perkRank) { return 1.0 + 0.6 * std::clamp(seconds / SettleSeconds(perkRank), 0.0, 1.0); }
inline double Quality(double sightedCone) {
    return sightedCone > 0 ? std::clamp(std::sqrt(0.6 / sightedCone), 0.75, 1.3) : 1.0;
}

// Everything about the shooter and the moment, as one number: twice as good means half the circle's area.
inline double Skill(const Conditions& c) {
    double s = Movement(c.targetSpeed) * Movement(c.playerSpeed) * AimTime(c.aimSeconds, c.perkRank);
    if (c.crouched) s *= 1.25;
    s *= 1.0 + 0.15 * std::clamp(c.perkRank, 0, 5);
    s *= 1.0 + 0.01 * std::clamp(c.level - 1, 0, 50);
    s *= 1.0 + 0.03 * (std::clamp(c.perception, 1.0, 15.0) - 5.0);
    return s * Quality(c.sightedCone);
}

inline double ConeDegrees(const Conditions& c) {
    return std::clamp(BaseDegrees(c.type) * RangeWiden(c.type, c.meters) / std::sqrt(Skill(c)), 0.2, 15.0);
}

// The radius of the circle where the shots land, at this distance.
inline double SpreadRadius(double degrees, double distance) {
    return std::max(distance, 1.0) * std::tan(degrees * std::numbers::pi / 180.0);
}

// Chance that at least one of the shot's pellets lands on a target of radius `target` inside that circle.
inline double HitChance(double circle, double target, int pellets = 1) {
    const double share = circle > 0 ? std::min(1.0, (target * target) / (circle * circle)) : 1.0;
    return std::clamp(1.0 - std::pow(1.0 - share, std::max(pellets, 1)), 0.01, 1.0);
}

}
