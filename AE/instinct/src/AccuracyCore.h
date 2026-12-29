#pragma once
// A locked shot leaves the gun somewhere inside a cone. The cone depends on the gun, how you are shooting and your
// skill, not on the target; the chance to hit is how much of the circle, at the target, the target covers.
// No game types, so it is tested on its own.
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <numbers>
#include <string_view>
#include <vector>

namespace Scintilla::Accuracy {

// The chance is a bar of up to 100 points that the player fills: the gun and what is fitted to it, a settled aim,
// standing still and crouching, level, Perception and the weapon's perk. The shot being taken then shrinks the whole
// bar: beyond the gun's sweet spot, a moving target, a small part of the body. The shots are scattered to match.

struct Conditions {
    std::string_view type = "rifle";  // the HUD's weapon type
    double meters = 25;
    double targetSpeed = 0, playerSpeed = 0;  // metres a second
    double aimSeconds = 0;
    bool crouched = false;
    int perkRank = 0;        // of the perk that covers this weapon
    double perception = 5;
    int level = 1;
    double sightedCone = -1;  // the gun's own spread down the sights, degrees; 0 through a scope; below 0 unknown
    double perkWiden = 0;    // perks: how much wider the sweet spot is, as a share
    double moveScale = 1;    // perks: less is lost by moving
    double settleScale = 1;  // perks: the aim settles sooner
    double size = 1;         // the thing aimed at, against a person's body
};

// The name shown beside the chance.
inline const char* RangeName(double meters) {
    return meters < 5 ? "very close" : meters < 12 ? "close" : meters < 28 ? "medium" : meters < 55 ? "long" : "very long";
}

// The span in metres where a new character loses nothing to distance, how much is lost right up close, and how
// steeply it falls away beyond.
struct Spot { double from, to, closeLoss, falloff; };  // not near/far: Windows claims those words
inline Spot SweetSpot(std::string_view type) {
    if (type == "shotgun") return {0, 8, 0.0, 1.8};
    if (type == "pistol") return {3, 15, 0.0, 1.4};
    if (type == "automatic") return {8, 20, 0.15, 1.3};
    if (type == "heavy" || type == "launcher") return {10, 25, 0.25, 1.3};
    if (type == "marksman") return {30, 70, 0.6, 1.0};  // anything scoped
    return {15, 35, 0.3, 1.1};
}

// How much wider the span has grown: the perk, then 0.3% a level and 2% a point of Perception over 5.
inline double Widening(const Conditions& c) {
    return std::max(0.8, 1.0 + c.perkWiden + 0.003 * std::clamp(c.level - 1, 0, 49)
        + 0.02 * (std::clamp(c.perception, 1.0, 15.0) - 5.0));
}

// 1 inside the sweet spot, less outside it.
inline double InRange(const Conditions& c) {
    const Spot spot = SweetSpot(c.type);
    const double wide = Widening(c), from = spot.from / wide, to = spot.to * wide;
    if (c.meters > to) return std::pow(to / c.meters, spot.falloff);
    if (c.meters < from) return 1.0 - spot.closeLoss * (from - std::max(c.meters, 0.0)) / from;
    return 1.0;
}

// Each rank of the right perk settles the aim sooner.
inline double SettleSeconds(int perkRank) { return 3.0 - 0.3 * std::clamp(perkRank, 0, 5); }

// 0 when still, 1 at a run.
inline double Moving(double speed) { return std::clamp((speed - 0.3) / 3.2, 0.0, 1.0); }
inline double Settle(const Conditions& c) { return SettleSeconds(c.perkRank) * c.settleScale; }

// The most each part of the bar can give. Together they make 100.
inline constexpr double kGunPoints = 30, kAimPoints = 15, kStillPoints = 10, kCrouchPoints = 5, kLevelPoints = 15,
    kPerceptionPoints = 10, kPerkPoints = 15;
inline constexpr double kTypicalGun = 18;  // what an unknown gun counts as

// The game's own spread figure for the gun with its mods: 2.2 degrees or worse gives the least, 0.6 or better all.
// A shotgun's figure is the spread of its pellets, many times wider, so it is brought to the same scale.
inline double GunPoints(const Conditions& c) {
    if (c.sightedCone < 0) return kTypicalGun;
    const double cone = c.type == "shotgun" ? c.sightedCone / 12.0 : c.sightedCone;
    return kGunPoints * std::clamp((2.2 - cone) / 1.6, 0.3, 1.0);
}
inline double AimPoints(const Conditions& c) { return kAimPoints * std::clamp(c.aimSeconds / Settle(c), 0.0, 1.0); }
inline double MovingPoints(const Conditions& c) { return kStillPoints * c.moveScale * Moving(c.playerSpeed); }  // lost
inline double StancePoints(const Conditions& c) {
    return kStillPoints - MovingPoints(c) + (c.crouched ? kCrouchPoints : 0.0);
}
inline double LevelPoints(const Conditions& c) {
    return 1.0 + (kLevelPoints - 1.0) * std::clamp(c.level - 1, 0, 49) / 49.0;
}
inline double PerceptionPoints(const Conditions& c) { return std::clamp(c.perception, 1.0, kPerceptionPoints); }
inline double PerkPoints(const Conditions& c) { return kPerkPoints * std::clamp(c.perkRank, 0, 5) / 5.0; }

// What the player brings, 0 to 1.
inline double Built(const Conditions& c) {
    return (GunPoints(c) + AimPoints(c) + StancePoints(c) + LevelPoints(c) + PerceptionPoints(c) + PerkPoints(c)) / 100.0;
}
inline double TargetMoving(const Conditions& c) { return 1.0 - 0.35 / 1.1 * Moving(c.targetSpeed); }

// No shot is certain, and none hopeless.
inline constexpr double kBestChance = 0.95;

// The chance to hit, 0 to 1. A target bigger than a person closes part of the gap to certain. `inSpot` leaves the
// distance out.
inline double Chance(const Conditions& c, bool inSpot = false) {
    double chance = Built(c) * (inSpot ? 1.0 : InRange(c)) * TargetMoving(c) * std::min(c.size, 1.0);
    if (c.size > 1.0) chance = 1.0 - std::pow(std::max(1.0 - chance, 0.0), c.size);
    return std::clamp(chance, 0.01, kBestChance);
}

// What is helping or hurting just now, for the icons by the ring: only what is making a difference.
struct Factor {
    const char* name;
    int sign;       // 1 helps, -1 hurts
    int delta = 0;  // points of hit chance, filled by Breakdown
};
inline std::vector<Factor> Factors(const Conditions& c) {
    std::vector<Factor> out;
    const auto add = [&](const char* name, int sign, bool differs) {
        if (differs) out.push_back({name, sign});
    };
    add("target", -1, TargetMoving(c) < 0.96);
    add("move", -1, MovingPoints(c) > 1.0);
    add("aim", -1, kAimPoints - AimPoints(c) > 1.0);
    add("crouch", 1, c.crouched);
    add("range", -1, InRange(c) < 0.96);
    add("gun", 1, GunPoints(c) >= kTypicalGun + 4);
    add("gun", -1, GunPoints(c) <= kTypicalGun - 4);
    return out;
}

// Splits the chance into a base, in the sweet spot with none of the listed factors (and a typical gun), and what each
// adds or takes away, so that the base and the parts add up to the chance shown. What hurts is counted first. `percent` turns a chance,
// 0 to 1, into the number shown.
template <class Percent>
int Breakdown(const Conditions& c, std::vector<Factor>& factors, Percent percent) {
    if (factors.empty()) return static_cast<int>(percent(Chance(c)));
    std::vector<Factor*> order;
    for (const int sign : {-1, 1})
        for (auto& f : factors)
            if (f.sign == sign) order.push_back(&f);
    Conditions now = c;  // each listed thing is taken away, then put back one by one; the rest stays in the base
    bool inSpot = false;
    for (const auto* f : order) {
        const std::string_view name = f->name;
        if (name == "target") now.targetSpeed = 0;
        else if (name == "move") now.playerSpeed = 0;
        else if (name == "aim") now.aimSeconds = 1000;
        else if (name == "crouch") now.crouched = false;
        else if (name == "gun") now.sightedCone = -1;
        else if (name == "range") inSpot = true;
    }
    const auto value = [&] { return static_cast<int>(percent(Chance(now, inSpot))); };
    const int base = value();
    int before = base;
    for (auto* f : order) {
        const std::string_view name = f->name;
        if (name == "target") now.targetSpeed = c.targetSpeed;
        else if (name == "move") now.playerSpeed = c.playerSpeed;
        else if (name == "aim") now.aimSeconds = c.aimSeconds;
        else if (name == "crouch") now.crouched = c.crouched;
        else if (name == "gun") now.sightedCone = c.sightedCone;
        else if (name == "range") inSpot = false;
        const int after = value();
        f->delta = after - before;
        before = after;
    }
    return base;
}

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
