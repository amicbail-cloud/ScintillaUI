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

// Every gun has a sweet spot: a span of distance where it hits best, falling away outside it. Levels, Perception and
// the weapon's perk widen the span. What is happening at the moment then cuts the chance, or closes part of the gap to
// certain, and the shots are scattered to match.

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
    double perkWiden = 0;    // perks: how much wider the sweet spot is, as a share
    double moveScale = 1;    // perks: less is lost by moving
    double settleScale = 1;  // perks: the aim settles sooner
    double size = 1;         // the thing aimed at, against a person's body
};

// The name shown beside the chance.
inline const char* RangeName(double meters) {
    return meters < 5 ? "very close" : meters < 12 ? "close" : meters < 28 ? "medium" : meters < 55 ? "long" : "very long";
}

// For a new character: the span in metres, the chance inside it at a person's body, how much is lost right up close,
// and how steeply it falls away beyond.
struct Spot { double from, to, peak, closeLoss, falloff; };  // not near/far: Windows claims those words
inline Spot SweetSpot(std::string_view type) {
    if (type == "shotgun") return {0, 8, 0.85, 0.0, 1.8};
    if (type == "pistol") return {3, 15, 0.70, 0.0, 1.4};
    if (type == "automatic") return {8, 20, 0.60, 0.15, 1.3};
    if (type == "heavy" || type == "launcher") return {10, 25, 0.55, 0.25, 1.3};
    if (type == "marksman") return {30, 70, 0.65, 0.6, 1.0};  // anything scoped
    return {15, 35, 0.65, 0.3, 1.1};
}

// How much wider the span has grown: the perk, then 0.3% a level and 2% a point of Perception over 5.
inline double Widening(const Conditions& c) {
    return std::max(0.8, 1.0 + c.perkWiden + 0.003 * std::clamp(c.level - 1, 0, 49)
        + 0.02 * (std::clamp(c.perception, 1.0, 15.0) - 5.0));
}

// The chance at this distance before anything about the character or the moment.
inline double AtDistance(const Conditions& c) {
    const Spot spot = SweetSpot(c.type);
    const double wide = Widening(c), from = spot.from / wide, to = spot.to * wide;
    if (c.meters > to) return spot.peak * std::pow(to / c.meters, spot.falloff);
    if (c.meters < from) return spot.peak * (1.0 - spot.closeLoss * (from - std::max(c.meters, 0.0)) / from);
    return spot.peak;
}

// Each rank of the right perk settles the aim sooner.
inline double SettleSeconds(int perkRank) { return 3.0 - 0.3 * std::clamp(perkRank, 0, 5); }

// 0 when still, 1 at a run.
inline double Moving(double speed) { return std::clamp((speed - 0.3) / 3.2, 0.0, 1.0); }
inline double Settle(const Conditions& c) { return SettleSeconds(c.perkRank) * c.settleScale; }

// Each of these is 1 when it makes no difference.
inline double Skill(const Conditions& c) {
    return (1.0 + 0.008 * std::clamp(c.level - 1, 0, 49)) * (1.0 + 0.04 * (std::clamp(c.perception, 1.0, 15.0) - 5.0));
}
inline double TargetMoving(const Conditions& c) { return 1.0 - 0.35 / 1.1 * Moving(c.targetSpeed); }
inline double OwnMove(const Conditions& c) { return 1.0 - 0.45 / 1.1 * c.moveScale * Moving(c.playerSpeed); }
inline double Settling(const Conditions& c) { return (1.0 + 0.5 * std::clamp(c.aimSeconds / Settle(c), 0.0, 1.0)) / 1.5; }
inline double Crouch(const Conditions& c) { return c.crouched ? 1.2 : 1.0; }
inline double Quality(double sightedCone) {
    return sightedCone > 0 ? std::clamp(std::sqrt(0.6 / sightedCone), 0.75, 1.3) : 1.0;
}

// No shot is certain, and none hopeless.
inline constexpr double kBestChance = 0.95;

// Penalties cut the chance directly; what helps closes part of the gap to certain.
inline double Combine(double chance, std::initializer_list<double> times) {
    double help = 1, hurt = 1;
    for (const double t : times) (t > 1 ? help : hurt) *= t;
    return std::clamp((1.0 - std::pow(1.0 - chance, help)) * hurt, 0.01, kBestChance);
}

// The chance to hit, 0 to 1.
inline double Chance(const Conditions& c) {
    return Combine(AtDistance(c),
        {Skill(c), c.size, TargetMoving(c), OwnMove(c), Settling(c), Crouch(c), Quality(c.sightedCone)});
}

// What is helping or hurting just now, for the icons by the ring: only what is making a difference.
struct Factor {
    const char* name;
    int sign;      // 1 helps, -1 hurts
    double times;  // the multiplier it stands for
    int delta = 0;  // points of hit chance, filled by Breakdown
};
inline std::vector<Factor> Factors(const Conditions& c) {
    std::vector<Factor> out;
    const auto add = [&](const char* name, double times) {
        if (times > 1.04) out.push_back({name, 1, times});
        else if (times < 0.96) out.push_back({name, -1, times});
    };
    add("target", TargetMoving(c));
    add("move", OwnMove(c));
    add("aim", Settling(c));
    add("crouch", Crouch(c));
    add("range", AtDistance(c) / SweetSpot(c.type).peak);  // only ever hurts: outside the span
    add("gun", Quality(c.sightedCone));
    return out;
}

// Splits the chance into a base, in the sweet spot with none of the listed factors, and what each adds or takes away,
// so that the base and the parts add up to the chance shown. What hurts is counted first. `percent` turns a chance,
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
        else if (name == "gun") now.sightedCone = 0;
        else if (name == "range") inSpot = true;
    }
    const auto value = [&] {
        const double at = inSpot ? SweetSpot(now.type).peak : AtDistance(now);
        return static_cast<int>(percent(Combine(at, {Skill(now), now.size, TargetMoving(now), OwnMove(now),
            Settling(now), Crouch(now), Quality(now.sightedCone)})));
    };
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
