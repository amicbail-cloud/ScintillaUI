#pragma once
// The chance to hit. In optimal conditions the character and gun are worth up to 100 points; everything about the shot
// being taken then shrinks or grows that bar. The shots are scattered in a cone sized to match, each pellet of a
// shotgun on its own. No game types, so it is tested on its own.
#include "TuningCore.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <initializer_list>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

namespace Scintilla::Accuracy {

// Which of the target's states is in play; only the biggest counts.
struct TargetState {
    bool down = false;     // knocked down or staggered
    bool unaware = false;  // has not noticed anyone
    bool busy = false;     // fighting someone else
    bool held = false;     // Dogmeat has hold of it
};

struct Conditions {
    // The kind of gun, a scope aside: shotgun, pistol, automatic, heavy, launcher or rifle.
    std::string_view type = "rifle";
    double meters = 20;

    // The character and the gun: what fills the bar.
    int level = 1;
    double perception = 5;
    int perkRank = 0;         // of the perk that covers this gun
    double sightedCone = -1;  // the gun's own spread down the sights, degrees; below 0 unknown

    // The sweet spot.
    double perkWiden = 0;  // perks: how much wider it is, as a share
    double barrel = 1;     // the gun's range figure against the plain gun's
    double scope = 0;      // magnification; 0 without a scope

    // The player.
    double playerSpeed = 0;  // metres a second
    bool jumping = false, sprinting = false;
    bool crouched = false, braced = false;
    double tight = 0;        // 0 in the open to 1 with walls close on both sides
    int crippledArms = 0;
    double unsettled = 0;    // 0 settled to 1 just brought up
    bool breath = false;     // holding breath through a scope
    double moveScale = 1;    // perks: less is lost by moving

    // The target.
    double across = 0;  // metres a second across the view
    bool cover = false;
    TargetState state;
    double size = 1;  // by the kind of creature
    double part = 1;  // the body part aimed at, against its torso
    const char* partName = "part";  // head, arm or leg: what the part figure is for

    // What is carried or taken.
    bool vatsEnhanced = false, stalker = false, mentats = false;
};

inline constexpr double kTypicalShare = 0.6;  // of the gun's points, for a gun whose spread is unknown
inline double Pct(int figure) { return figure / 100.0; }
inline double BestChance() { return Pct(tuning.cap); }          // no shot is certain
inline double CoverShare() { return 1.0 - Pct(tuning.cover); }  // left of the chance with the target partly behind cover
// How much of the settle penalty one shot brings back: 7/30 as designed.
inline double PerShot() { return tuning.kick / 23.0 * (7.0 / 30); }

// The name shown beside the chance.
inline const char* RangeName(double meters) {
    return meters < 5 ? "very close" : meters < 12 ? "close" : meters < 28 ? "medium" : meters < 55 ? "long" : "very long";
}

// How far a new character's gun loses nothing to distance, and how steeply the chance falls away beyond.
struct Spot { double to, falloff; };
inline Spot SweetSpot(std::string_view type) {
    const auto spot = [](int to, int fall) { return Spot{static_cast<double>(to), fall / 10.0}; };
    if (type == "shotgun") return spot(tuning.rangeShotgun, tuning.fallShotgun);
    if (type == "pistol") return spot(tuning.rangePistol, tuning.fallPistol);
    if (type == "automatic") return spot(tuning.rangeAuto, tuning.fallAuto);
    if (type == "heavy" || type == "launcher") return spot(tuning.rangeHeavy, tuning.fallHeavy);
    return spot(tuning.rangeRifle, tuning.fallRifle);
}

// How much wider the sweet spot has grown: the perk, then 0.3% a level and 2% a point of Perception over 5.
inline double Widening(const Conditions& c) {
    return std::max(0.8, 1.0 + c.perkWiden + tuning.widenLevel / 1000.0 * std::clamp(c.level - 1, 0, 49)
        + Pct(tuning.widenPer) * (std::clamp(c.perception, 1.0, 15.0) - 5.0));
}

// A scope's magnification stretches the sweet spot: 2x by 15%, 4x by 40%, 6x by 60%, 10x by 100%.
inline double ScopeReach(double magnification) {
    if (magnification <= 0) return 1.0;
    const double m = std::clamp(magnification, 2.0, 10.0);
    const double two = 1 + Pct(tuning.scope2), four = 1 + Pct(tuning.scope4), six = 1 + Pct(tuning.scope6),
        ten = 1 + Pct(tuning.scope10);
    if (m <= 4) return two + (four - two) * (m - 2) / 2;
    if (m <= 6) return four + (six - four) * (m - 4) / 2;
    return six + (ten - six) * (m - 6) / 4;
}

inline double BareSpot(const Conditions& c) {
    return SweetSpot(c.type).to * Widening(c) * std::clamp(c.barrel, 0.7, 1.3);
}
inline double Reach(const Conditions& c) { return BareSpot(c) * ScopeReach(c.scope); }
inline double InRange(const Conditions& c) {
    const double to = Reach(c);
    return c.meters > to ? std::pow(to / c.meters, SweetSpot(c.type).falloff) : 1.0;
}
inline bool CloseUp(const Conditions& c) { return c.meters <= BareSpot(c) / 4; }

// Holding breath through a scope: +15% from twice the magnification in metres, fading to nothing at the magnification,
// and on down to -15% right up close.
inline double Breath(const Conditions& c) {
    if (!c.breath || c.scope <= 0) return 1.0;
    const double m = std::clamp(c.scope, 2.0, 10.0);
    return 1.0 + Pct(tuning.breath) * std::clamp((c.meters - m) / m, -1.0, 1.0);
}

// The share of the bar lost by moving: 15% at a walk, 40% running or jumping.
inline double Moving(const Conditions& c) {
    const double walk = Pct(tuning.walk), run = Pct(tuning.run);
    if (c.jumping) return run;
    const double v = c.playerSpeed;
    double lost = c.sprinting ? run
        : v <= 0.3 ? 0.0
        : v < 1.2  ? walk * (v - 0.3) / 0.9
        : v <= 2.5 ? walk
                   : walk + (run - walk) * std::clamp(v - 2.5, 0.0, 1.0);
    return lost * c.moveScale;
}

inline double Across(const Conditions& c) {
    const double share = std::clamp((c.across - 0.3) / 3.2, 0.0, 1.0);
    return 1.0 - Pct(tuning.across) * share * (1.0 - 0.5 * std::clamp(c.tight, 0.0, 1.0));
}

inline double TightBonus(const Conditions& c) {
    const double most = c.type == "shotgun" || c.type == "pistol" ? Pct(tuning.tightShort)
        : c.type == "automatic" ? Pct(tuning.tightAuto) : 0.0;
    return most * std::clamp(c.tight, 0.0, 1.0);
}

// Crouching, bracing and a tight space together give no more than the cap.
struct Stance { double crouch, braced, tight; };
inline Stance StanceOf(const Conditions& c) {
    Stance s{c.crouched ? 1.0 + Pct(tuning.crouch) : 1.0, c.braced ? 1.0 + Pct(tuning.braced) : 1.0, 1.0 + TightBonus(c)};
    const double all = s.crouch * s.braced * s.tight;
    const double cap = 1.0 + Pct(tuning.stanceCap);
    if (all > cap) {
        // Each gives up the same share of its bonus, as powers, so together they come to exactly the cap.
        const double share = std::log(cap) / std::log(all);
        s = {std::pow(s.crouch, share), std::pow(s.braced, share), std::pow(s.tight, share)};
    }
    return s;
}

inline double GunPoints(const Conditions& c) {
    if (c.sightedCone < 0) return tuning.ptsGun * kTypicalShare;
    // A shotgun's figure is the spread of its pellets, many times wider, so it is brought to the same scale.
    const double cone = c.type == "shotgun" ? c.sightedCone / 12.0 : c.sightedCone;
    return tuning.ptsGun * std::clamp((2.2 - cone) / 1.6, 0.3, 1.0);
}
inline double PerkPoints(const Conditions& c) { return tuning.ptsPerk * std::clamp(c.perkRank, 0, 5) / 5.0; }
inline double PerceptionPoints(const Conditions& c) {
    return tuning.ptsPer * std::clamp(c.perception, 1.0, 10.0) / 10.0;
}
inline double LevelPoints(const Conditions& c) {
    const double all = tuning.ptsLevel, first = all / 10.0;
    return first + (all - first) * std::clamp(c.level - 1, 0, 49) / 49.0;
}

// What the player brings, 0 to 1.
inline double Built(const Conditions& c) {
    return (tuning.ptsBasic + GunPoints(c) + PerkPoints(c) + PerceptionPoints(c) + LevelPoints(c)) / 100.0;
}

// The aim takes 2 seconds to settle with a pistol or shotgun and 3 with anything else; each perk rank takes off a tenth.
inline double SettleSeconds(std::string_view type, int perkRank) {
    const double base = (type == "pistol" || type == "shotgun" ? tuning.settleShort : tuning.settleLong) / 10.0;
    return base * (1.0 - Pct(tuning.settleRank) * std::clamp(perkRank, 0, 5));
}

// The settle penalty after some time and some shots. `recoil` is the gun's against the plain gun's.
inline double Unsettle(double unsettled, double dt, double seconds, int shots, double recoil) {
    unsettled -= dt / std::max(seconds, 0.1);
    unsettled = std::max(unsettled, 0.0);
    return std::min(1.0, unsettled + shots * PerShot() * std::clamp(recoil, 0.4, 1.6));
}

// Small creatures are harder to hit and big ones easier, told apart by the race's name.
inline double SizeOf(std::string_view race) {
    std::string name(race);
    for (auto& ch : name) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    const auto any = [&](std::initializer_list<const char*> words) {
        for (const char* word : words)
            if (name.find(word) != std::string::npos) return true;
        return false;
    };
    if (any({"dogmeat"})) return 1.0;
    if (any({"behemoth", "deathclaw", "sentrybot", "mirelurkqueen"})) return 1.0 + Pct(tuning.sizeHuge);
    if (any({"supermutant", "yaoguai"})) return 1.0 + Pct(tuning.sizeLarge);
    if (any({"bloatfly", "bloodbug", "radroach", "stingwing"})) return 1.0 - Pct(tuning.sizeTiny);
    if (any({"molerat", "viciousdog", "raiderdog", "turret", "eyebot"})) return 1.0 - Pct(tuning.sizeSmall);
    return 1.0;
}

// A body part against the torso, from the game's own V.A.T.S. figures for the creature.
inline double PartShare(int part, int torso) {
    if (part <= 0 || torso <= 0) return 1.0;
    return std::clamp(static_cast<double>(part) / torso, 0.1, 1.0);
}

inline double StateBonus(const TargetState& s) {
    return s.down ? Pct(tuning.down) : s.unaware || s.held ? Pct(tuning.unaware) : s.busy ? Pct(tuning.busy) : 0.0;
}

// One thing helping or hurting just now: what it multiplies the bar by, and its icon.
struct Factor {
    const char* name;
    int sign;          // 1 helps, -1 hurts
    double times = 1;  // what it multiplies by
    int delta = 0;     // points of hit chance, filled by Breakdown
};

// Everything that is making a difference. "range" below 1 and "cover" are marked so that Breakdown can treat them in
// their own places. Each name is an icon on screen.
inline std::vector<Factor> Factors(const Conditions& c) {
    std::vector<Factor> out;
    const auto add = [&](const char* name, double times) {
        if (std::abs(times - 1.0) > 0.005) out.push_back({name, times > 1 ? 1 : -1, times});
    };
    add(c.partName, c.part);
    add(c.size > 1 ? "large" : "small", c.size);
    add("across", Across(c));
    add(c.jumping ? "jump" : c.sprinting || c.playerSpeed >= 3.0 ? "run" : "walk", 1.0 - Moving(c));
    add("aim", 1.0 - Pct(tuning.unsettled) * std::clamp(c.unsettled, 0.0, 1.0));
    add("arm", std::pow(1.0 - Pct(tuning.arm), std::clamp(c.crippledArms, 0, 2)));
    const Stance stance = StanceOf(c);
    add("crouch", stance.crouch);
    add("braced", stance.braced);
    add("tight", stance.tight);
    add("close", CloseUp(c) ? 1.0 + Pct(tuning.close) : 1.0);
    const double breath = Breath(c);
    add(breath > 1 ? "breath" : "bclose", breath);
    add(c.state.down ? "down" : c.state.held ? "dog" : c.state.unaware ? "unaware" : "busy", 1.0 + StateBonus(c.state));
    add("vats", c.vatsEnhanced ? 1.0 + Pct(tuning.vats) : 1.0);
    add("stalker", c.stalker ? 1.0 + Pct(tuning.stalker) : 1.0);
    add("mentats", c.mentats ? 1.0 + Pct(tuning.mentats) : 1.0);
    add("range", InRange(c));
    add("cover", c.cover ? CoverShare() : 1.0);
    return out;
}

// The bar after everything but distance and cover: where perk points are added.
inline double Grown(const Conditions& c) {
    double chance = Built(c);
    for (const auto& f : Factors(c))
        if (std::string_view(f.name) != "range" && std::string_view(f.name) != "cover") chance *= f.times;
    return chance;
}

// The accuracy of the shot itself, 0 to 1: what the spread is sized for. Cover is left out, since the wall does its own
// blocking.
inline double Aim(const Conditions& c, double perkPoints = 0) {
    return std::clamp((Grown(c) + perkPoints) * InRange(c), 0.01, BestChance());
}

// The chance shown.
inline double Chance(const Conditions& c, double perkPoints = 0) {
    return Aim(c, perkPoints) * (c.cover ? CoverShare() : 1.0);
}

// Points one perk adds, under its icon's name.
struct Points {
    const char* name;
    double points;
};

// Splits the chance shown into a base (what the player and gun are worth with nothing helping or hurting) and what each
// condition and perk adds or takes away, so that base and parts add up. What hurts is counted first. `percent` turns an
// accuracy into the number shown. The two optimal conditions that add nothing are listed with 0.
template <class Parts, class Percent>
int Breakdown(const Conditions& c, std::vector<Factor>& factors, const Parts& perks, Percent percent) {
    factors = Factors(c);
    std::vector<Factor> on;  // copies: the list grows as we go
    double points = 0;
    const double built = Built(c);
    const auto value = [&] {
        double chance = built, range = 1, cover = 1;
        for (const auto& f : on) {
            const std::string_view name = f.name;
            if (name == "range") range = f.times;
            else if (name == "cover") cover = f.times;
            else chance *= f.times;
        }
        const int shot = static_cast<int>(percent(std::clamp((chance + points) * range, 0.01, BestChance())));
        return static_cast<int>(std::lround(shot * cover));
    };
    const int base = value();
    int before = base;
    const auto step = [&](Factor& f) {
        const int after = value();
        f.delta = after - before;
        before = after;
    };
    for (auto& f : factors)
        if (f.sign < 0) { on.push_back(f); step(f); }
    for (auto& f : factors)
        if (f.sign > 0) { on.push_back(f); step(f); }
    for (const auto& perk : perks) {
        if (perk.points <= 0) continue;
        Factor f{perk.name, 1};
        points += perk.points;
        step(f);
        factors.push_back(f);
    }
    // Past the sweet spot has an icon of its own; in it, and a target standing still, show though they add nothing.
    for (auto& f : factors)
        if (std::string_view(f.name) == "range") f.name = "far";
    if (InRange(c) >= 1.0) factors.push_back({"sweet", 1});
    if (c.across <= 0.3) factors.push_back({"still", 1});
    return base;
}

// The smallest circle allowed, so that even the best shot can miss.
inline double LeastRadius(double target) { return target / BestChance(); }

// The radius of the circle where the shots land, at this distance.
inline double SpreadRadius(double degrees, double distance) {
    return std::max(distance, 1.0) * std::tan(degrees * std::numbers::pi / 180.0);
}

// The circle that gives a wanted chance for each shot or pellet: the other way round from HitChance.
inline double CircleFor(double chance, double target) { return target / std::clamp(chance, 0.01, BestChance()); }

// Chance that a shot, or one pellet, lands on a target of radius `target` inside that circle.
inline double HitChance(double circle, double target) {
    // The game picks each shot's angle off the line evenly, from none to the cone's edge, then spins it round. Shots
    // therefore bunch towards the middle, and the share that land goes by the radius, not by the area.
    return std::clamp(circle > 0 ? target / circle : 1.0, 0.01, BestChance());
}

}
