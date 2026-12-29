#pragma once
// What the game's own perks give the lock. Every figure here was read from the perk records in Fallout4.esm and
// DLCNukaWorld.esm, with the same weapon conditions. No game types, so it is tested on its own.
#include <algorithm>
#include <array>

namespace Scintilla::Perks {

// The held weapon, by the keywords the perks themselves test.
struct Weapon {
    bool pistol = false, rifle = false, automatic = false, heavy = false, shotgun = false;
    bool hasScope = false;    // HasScope
    bool bigStagger = false;  // BigStagger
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

// Gunslinger's longer pistol range: distance counts for less.
inline double RangeScale(const Weapon& w, const Ranks& r) {
    if (!IsPistol(w)) return 1.0;
    return r.gunslinger >= 3 ? 1.5 : r.gunslinger == 2 ? 1.25 : 1.0;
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

// Points of hit chance on top of `chance` (0 to 1). `focused` is the aim held steady on one part.
inline double Bonus(const Weapon& w, const Ranks& r, Part part, bool focused, double chance) {
    double bonus = 0;
    if (r.awareness >= 2) bonus += chance * 0.05;
    if (focused) bonus += r.concentrated >= 3 ? 0.20 : r.concentrated >= 1 ? 0.10 : 0.0;
    if (part == Part::Head) {
        if (r.sniper >= 3 && IsRifle(w) && w.hasScope) bonus += 0.25;
        if (r.killshot) bonus += 0.20;
    }
    return bonus;
}

// The aim has to stay this long on one part before a perk's effect is on offer.
inline constexpr double kFocusSeconds = 3.0;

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
    bool Ready() const { return seconds >= kFocusSeconds; }
};

// Whether the limb a shot landed on (the game's limb number) is the part aimed at.
inline bool Struck(Part part, unsigned limb) {
    switch (part) {
        case Part::Torso: return limb == 0x0 || limb == 0xFFFFFFFFu;
        case Part::Head: return limb == 0x1 || limb == 0x2 || limb == 0x3 || limb == 0x5;
        case Part::Arm: return limb >= 0x6 && limb <= 0x9;
        default: return limb >= 0xA && limb <= 0xF;
    }
}

}
