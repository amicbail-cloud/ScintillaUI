#pragma once
// What the game's own perks give the lock. Every figure here was read from the perk records in Fallout4.esm and
// DLCNukaWorld.esm, with the same weapon conditions. No game types, so it is tested on its own.
#include "TuningCore.h"
#include <algorithm>
#include <array>

namespace Scintilla::Perks {

// The held weapon, by the keywords the perks themselves test.
struct Weapon {
    bool pistol = false, rifle = false, automatic = false, heavy = false, shotgun = false;
    bool hasScope = false;    // HasScope
    bool bigStagger = false;  // BigStagger
    bool vatsEnhanced = false, stalker = false;  // legendary effects, by their keywords
};

// Ranks held.
struct Ranks {
    int gunslinger = 0, rifleman = 0, commando = 0, heavy = 0, sniper = 0;
    int awareness = 0, concentrated = 0, steadyAim = 0;
    bool killshot = false;  // MacCready
};

enum class Effect { Knockdown, Disarm, Cripple, Stagger };
inline constexpr int kEffects = 4;
enum class Part { Torso, Head, Arm, Leg };

inline const char* Name(Effect e) {
    constexpr const char* names[] = {"knockdown", "disarm", "cripple", "stagger"};
    return names[static_cast<int>(e)];
}

// Which effects aiming at a part can bring: torso knocks down, an arm disarms, a leg staggers, any part cripples.
inline bool Allowed(Effect e, Part part) {
    switch (e) {
        case Effect::Knockdown: return part == Part::Torso;
        case Effect::Disarm: return part == Part::Arm;
        case Effect::Stagger: return part == Part::Leg;
        default: return true;
    }
}

inline bool IsPistol(const Weapon& w) { return w.pistol && !w.automatic && !w.heavy; }
inline bool IsRifle(const Weapon& w) { return w.rifle && !w.automatic && !w.heavy; }
inline bool IsAutomatic(const Weapon& w) { return w.automatic && !w.heavy; }

// The perk's own chance, in percent, for each effect with this weapon; 0 without the perk.
inline std::array<int, kEffects> Chances(const Weapon& w, const Ranks& r) {
    int knockdown = 0, disarm = 0, cripple = 0, stagger = 0;
    if (IsRifle(w) && w.hasScope && r.sniper >= 2) knockdown = 16;
    if (IsPistol(w)) {
        if (r.gunslinger >= 5) disarm = cripple = 8;
        else if (r.gunslinger == 4) disarm = 6;
    }
    if (IsRifle(w)) {
        if (r.rifleman >= 5) cripple = 8;
        else if (r.rifleman == 4) cripple = 6;
    }
    if (IsAutomatic(w)) {
        if (r.commando >= 5) stagger = 6;
        else if (r.commando == 4) stagger = 4;
    }
    if (w.heavy && r.heavy >= 4) {
        const int fourth = w.bigStagger ? 11 : 2;
        // Rank 5 rolls its own 4% on top of rank 4's.
        stagger = r.heavy >= 5 ? 100 - (100 - fourth) * 96 / 100 : fourth;
    }
    return {knockdown, disarm, cripple, stagger};
}

// How much wider the weapon perk makes the gun's sweet spot, as a share. Gunslinger has the game's own figures; the
// others have none in the game, so they get 8% a rank.
inline double RangeBonus(const Weapon& w, const Ranks& r) {
    if (IsPistol(w)) return r.gunslinger >= 3 ? 0.5 : r.gunslinger == 2 ? 0.25 : 0.0;
    const int rank = w.heavy ? r.heavy : w.automatic ? r.commando : w.rifle ? r.rifleman : 0;
    return tuning.widenRank / 100.0 * std::clamp(rank, 0, 5);
}

// What holding the aim steady adds to the game's own chance, in points.
inline int FocusBonus() { return tuning.focusBonus; }

// The chance of each effect once the aim has been held.
inline std::array<int, kEffects> Focused(const Weapon& w, const Ranks& r) {
    auto out = Chances(w, r);
    for (int i = 0; i < kEffects; ++i) {
        if (out[i] <= 0) continue;
        if (i == static_cast<int>(Effect::Stagger) && w.heavy && r.heavy >= 5) {
            // Only rank 5's own roll is raised; rank 4's still rolls beside it.
            const int fourth = w.bigStagger ? 11 : 2;
            out[i] = 100 - (100 - fourth) * (100 - 4 - FocusBonus()) / 100;
        } else
            out[i] += FocusBonus();
    }
    return out;
}

// One of the game's perk rolls: which perk and rank, the entry point it sits on (51 casts a spell, 115 damages the limb
// hit), and the number its condition tests a random percentage against.
enum class Line { Gunslinger, Rifleman, Commando, Heavy, Sniper };
struct Roll {
    unsigned perk;
    Line line;
    int rank, entry, value;
    Effect effect;
};
inline constexpr Roll kRolls[] = {
    {0x4C92B, Line::Sniper, 2, 51, 15, Effect::Knockdown},
    {0x6FA1E, Line::Gunslinger, 4, 51, 5, Effect::Disarm},
    {0x65E24, Line::Gunslinger, 5, 51, 7, Effect::Disarm},
    {0x65E24, Line::Gunslinger, 5, 115, 7, Effect::Cripple},
    {0x6FA20, Line::Rifleman, 4, 115, 5, Effect::Cripple},
    {0x65E52, Line::Rifleman, 5, 115, 7, Effect::Cripple},
    {0x6FA24, Line::Commando, 4, 51, 3, Effect::Stagger},
    {0x65E0D, Line::Commando, 5, 51, 5, Effect::Stagger},
    {0x65E2A, Line::Heavy, 4, 51, 10, Effect::Stagger},
    {0x65E2A, Line::Heavy, 4, 51, 1, Effect::Stagger},
    {0x65E2B, Line::Heavy, 5, 51, 3, Effect::Stagger},
};

// Whether this roll is the one to raise, for the effects wanted with this weapon and these ranks.
inline bool Raise(const Roll& roll, const std::array<int, kEffects>& wanted, const Ranks& r) {
    if (wanted[static_cast<int>(roll.effect)] <= 0) return false;
    switch (roll.line) {
        case Line::Gunslinger: return r.gunslinger == roll.rank;
        case Line::Rifleman: return r.rifleman == roll.rank;
        case Line::Commando: return r.commando == roll.rank;
        case Line::Heavy: return r.heavy == roll.rank;
        default: return r.sniper >= roll.rank;
    }
}

// The perks' steadier hip fire, used here as less accuracy lost while moving.
inline double MoveScale(const Weapon& w, const Ranks& r) {
    double scale = 1.0;
    if (IsAutomatic(w)) scale *= r.commando >= 3 ? 0.8 : r.commando == 2 ? 0.9 : 1.0;
    if (w.heavy) scale *= r.heavy >= 3 ? 0.8 : r.heavy == 2 ? 0.9 : 1.0;
    // The perk also wants no scope view, which third person never is.
    if (!w.shotgun) scale *= r.steadyAim >= 2 ? 0.6 : r.steadyAim == 1 ? 0.8 : 1.0;
    return scale;
}

// Sniper's steadier scope: the aim settles in half the time.
inline double SettleScale(const Weapon& w, const Ranks& r) { return w.hasScope && r.sniper >= 1 ? 0.5 : 1.0; }

// What each perk adds on its own, under its icon's name.
struct Share {
    const char* name;
    double points;
};

// Points of hit chance on top of `chance` (0 to 1), perk by perk. `focused` is the aim held steady on one part.
inline std::array<Share, 4> Shares(const Weapon& w, const Ranks& r, Part part, bool focused, double chance) {
    const bool head = part == Part::Head;
    return {{{"aware", r.awareness >= 2 ? chance * 0.05 : 0.0},
        {"focus", !focused ? 0.0 : r.concentrated >= 3 ? 0.20 : r.concentrated >= 1 ? 0.10 : 0.0},
        {"sniper", head && r.sniper >= 3 && IsRifle(w) && w.hasScope ? 0.25 : 0.0},
        {"killshot", head && r.killshot ? 0.20 : 0.0}}};
}

inline double Bonus(const Weapon& w, const Ranks& r, Part part, bool focused, double chance) {
    double bonus = 0;
    for (const auto& share : Shares(w, r, part, focused, chance)) bonus += share.points;
    return bonus;
}

// The aim has to stay this long on one part before a perk's effect is on offer.
inline double FocusSeconds() { return tuning.focusSecs / 10.0; }

struct Focus {
    unsigned id = 0;
    int part = -1;
    double seconds = 0;
    // `steady` is aiming, with the target in sight.
    void Step(unsigned target, Part on, bool steady, double dt) {
        if (!steady || target != id || static_cast<int>(on) != part) seconds = 0;
        id = target;
        part = static_cast<int>(on);
        if (steady) seconds += dt;
    }
    bool Ready() const { return seconds >= FocusSeconds(); }
};

}
