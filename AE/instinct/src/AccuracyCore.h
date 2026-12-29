#pragma once
// A locked shot leaves the gun somewhere inside a cone. The cone depends on the gun, how you are shooting and your
// skill, not on the target; the chance to hit is how much of the circle, at the target, the target covers.
// No game types, so it is tested on its own.
#include <algorithm>
#include <cmath>
#include <numbers>
#include <string_view>
#include <vector>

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
    double rangeScale = 1;   // perks: distance counts for less
    double moveScale = 1;    // perks: less is lost by moving
    double settleScale = 1;  // perks: the aim settles sooner
};

// The name shown beside the chance.
inline const char* RangeName(double meters) {
    return meters < 5 ? "very close" : meters < 12 ? "close" : meters < 28 ? "medium" : meters < 55 ? "long" : "very long";
}

// The cone, as degrees either side of the aim, for a new character with a plain gun of each kind.
inline double BaseDegrees(std::string_view type) {
    if (type == "shotgun") return 9.0;
    if (type == "pistol") return 6.0;
    if (type == "automatic" || type == "heavy") return 7.5;
    if (type == "marksman") return 3.5;  // anything scoped
    return 5.0;                          // rifles and launchers
}

// How the gun's kind opens the cone at this distance: most spread past their reach, a scope wobbles up close.
inline double RangeWiden(std::string_view type, double meters) {
    if (type == "marksman") return 1.0 + 1.5 * std::clamp((18.0 - meters) / 15.0, 0.0, 1.0);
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

// 0 when still, 1 at a run.
inline double Moving(double speed) { return std::clamp((speed - 0.3) / 3.2, 0.0, 1.0); }
inline double Settle(const Conditions& c) { return SettleSeconds(c.perkRank) * c.settleScale; }
inline double AimTime(const Conditions& c, double seconds) { return 1.0 + 0.5 * std::clamp(seconds / Settle(c), 0.0, 1.0); }
inline double OwnMove(const Conditions& c) { return 1.1 - 0.45 * c.moveScale * Moving(c.playerSpeed); }
inline double Widen(const Conditions& c) { return RangeWiden(c.type, c.meters / c.rangeScale); }
inline double Quality(double sightedCone) {
    return sightedCone > 0 ? std::clamp(std::sqrt(0.6 / sightedCone), 0.75, 1.3) : 1.0;
}

// Progression: what the character has become. Perks add only what the game gives them (PerkCore.h).
inline double Training(const Conditions& c) {
    return (1.0 + 0.008 * std::clamp(c.level - 1, 0, 49))
        * (1.0 + 0.04 * (std::clamp(c.perception, 1.0, 15.0) - 5.0));
}

// The moment: how the shot is being taken.
inline double Handling(const Conditions& c) {
    double h = (1.1 - 0.35 * Moving(c.targetSpeed)) * OwnMove(c) * AimTime(c, c.aimSeconds);
    if (c.crouched) h *= 1.2;
    return h * Quality(c.sightedCone);
}

inline double RawDegrees(const Conditions& c) {
    return BaseDegrees(c.type) * Widen(c) / (Training(c) * Handling(c));
}
inline double ConeDegrees(const Conditions& c) {
    return std::clamp(RawDegrees(c), 0.2, 25.0);  // wide enough that a shotgun is no use far off
}

// What is helping or hurting just now, for the icons by the ring: only what is making a difference.
struct Factor {
    const char* name;
    int sign;      // 1 helps, -1 hurts
    double times;  // how much it tightens the circle, over doing without it
    int delta = 0;  // points of hit chance, filled by Breakdown
};
inline std::vector<Factor> Factors(const Conditions& c) {
    std::vector<Factor> out;
    const auto add = [&](const char* name, double times) {
        if (times > 1.04) out.push_back({name, 1, times});
        else if (times < 0.96) out.push_back({name, -1, times});
    };
    add("target", 1.1 - 0.35 * Moving(c.targetSpeed));
    add("move", OwnMove(c));
    // Settling counts against until it is nearly done.
    const double settled = AimTime(c, c.aimSeconds) / AimTime(c, 0.9 * Settle(c));
    out.push_back({"aim", c.aimSeconds >= 0.9 * Settle(c) ? 1 : -1, settled});
    if (c.crouched) out.push_back({"crouch", 1, 1.2});
    const double widen = Widen(c);
    if (c.type == "marksman") {
        const double overRifle = BaseDegrees("rifle") / (BaseDegrees("marksman") * widen);
        if (c.meters >= 18.0) out.push_back({"scope", 1, overRifle});
        else if (widen > 1.43) out.push_back({"scope", -1, overRifle});  // wider than a plain rifle this close
    } else {
        add("range", 1.0 / widen);
    }
    add("gun", Quality(c.sightedCone));
    return out;
}

// Splits the chance into a base, with none of the listed factors, and what each adds or takes away, so that the base
// and the parts add up to the chance shown. What hurts is counted first, so help is not hidden under the ceiling.
// `percent` turns a cone, in degrees before its limits, into a hit chance.
template <class Percent>
int Breakdown(double raw, std::vector<Factor>& factors, Percent percent) {
    std::vector<Factor*> order;
    for (const int sign : {-1, 1})
        for (auto& f : factors)
            if (f.sign == sign) order.push_back(&f);
    const auto after = [&](std::size_t applied) {  // the chance with that many of them counted
        double degrees = raw;
        for (std::size_t i = applied; i < order.size(); ++i) degrees *= order[i]->times;
        return static_cast<int>(percent(degrees));
    };
    const int base = after(0);
    for (std::size_t i = 0; i < order.size(); ++i) order[i]->delta = after(i + 1) - after(i);
    return base;
}

// No shot is certain.
inline constexpr double kBestChance = 0.95;

// The smallest circle allowed, so that even the best shot can miss.
inline double LeastRadius(double target) { return target / kBestChance; }

// The radius of the circle where the shots land, at this distance.
inline double SpreadRadius(double degrees, double distance) {
    return std::max(distance, 1.0) * std::tan(degrees * std::numbers::pi / 180.0);
}

// The circle that gives a wanted chance: the other way round from HitChance.
inline double CircleFor(double chance, double target, int pellets = 1) {
    const double wanted = std::clamp(chance, 0.01, kBestChance);
    const double share = 1.0 - std::pow(1.0 - wanted, 1.0 / std::max(pellets, 1));
    return target / share;
}

// Chance that at least one of the shot's pellets lands on a target of radius `target` inside that circle.
inline double HitChance(double circle, double target, int pellets = 1) {
    // The game picks each shot's angle off the line evenly, from none to the cone's edge, then spins it round. Shots
    // therefore bunch towards the middle, and the share that land goes by the radius, not by the area.
    const double share = circle > 0 ? std::min(1.0, target / circle) : 1.0;
    return std::clamp(1.0 - std::pow(1.0 - share, std::max(pellets, 1)), 0.01, kBestChance);
}

}
