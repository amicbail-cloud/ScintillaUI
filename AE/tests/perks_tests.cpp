#include "PerkCore.h"
#include <cassert>
#include <cmath>
#include <cstdio>

using namespace Scintilla::Perks;

int main() {
    const Weapon pistol{.pistol = true}, rifle{.rifle = true}, scoped{.rifle = true, .hasScope = true};
    const Weapon commando{.rifle = true, .automatic = true}, minigun{.heavy = true, .bigStagger = true};
    const int kd = 0, dis = 1, cri = 2, stg = 3;

    assert((Chances(pistol, {}) == std::array<int, 4>{0, 0, 0, 0}));
    assert(Chances(pistol, {.gunslinger = 4})[dis] == 6 && Chances(pistol, {.gunslinger = 4})[cri] == 0);
    assert(Chances(pistol, {.gunslinger = 5})[dis] == 8 && Chances(pistol, {.gunslinger = 5})[cri] == 8);
    assert(Chances(rifle, {.gunslinger = 5})[dis] == 0);
    assert(Chances(rifle, {.rifleman = 4})[cri] == 6 && Chances(rifle, {.rifleman = 5})[cri] == 8);
    assert(Chances(commando, {.rifleman = 5})[cri] == 0 && Chances(commando, {.commando = 4})[stg] == 4);
    assert(Chances(commando, {.commando = 5})[stg] == 6);
    assert(Chances(minigun, {.heavy = 3})[stg] == 0 && Chances(minigun, {.heavy = 4})[stg] == 11);
    assert(Chances(Weapon{.heavy = true}, {.heavy = 4})[stg] == 2);
    assert(Chances(minigun, {.heavy = 5})[stg] == 15);
    assert(Chances(scoped, {.sniper = 2})[kd] == 16 && Chances(scoped, {.sniper = 1})[kd] == 0);

    assert(Allowed(Effect::Knockdown, Part::Torso) && !Allowed(Effect::Knockdown, Part::Arm));
    assert(Allowed(Effect::Disarm, Part::Arm) && !Allowed(Effect::Disarm, Part::Leg));
    assert(Allowed(Effect::Stagger, Part::Leg) && !Allowed(Effect::Stagger, Part::Torso));
    for (auto p : {Part::Torso, Part::Head, Part::Arm, Part::Leg}) assert(Allowed(Effect::Cripple, p));

    assert(RangeBonus(pistol, {.gunslinger = 2}) == 0.25 && RangeBonus(pistol, {.gunslinger = 5}) == 0.5);
    assert(RangeBonus(rifle, {.gunslinger = 5}) == 0.0 && std::abs(RangeBonus(rifle, {.rifleman = 5}) - 0.4) < 1e-9);
    assert(std::abs(RangeBonus(commando, {.rifleman = 5, .commando = 2}) - 0.16) < 1e-9);

    // Holding the aim adds 7 points to the game's own chance, and only where there is one.
    assert(Focused(pistol, {.gunslinger = 5})[dis] == 15 && Focused(pistol, {.gunslinger = 4})[dis] == 13);
    assert(Focused(pistol, {.gunslinger = 4})[cri] == 0 && Focused(scoped, {.sniper = 2})[kd] == 23);
    assert(Focused(minigun, {.heavy = 4})[stg] == 18 && Focused(minigun, {.heavy = 5})[stg] == 21);

    // Only the rolls behind what is wanted are raised, and only for the rank that rolls.
    const auto raised = [](std::array<int, 4> wanted, const Ranks& ranks) {
        int n = 0;
        for (const auto& roll : kRolls) n += Raise(roll, wanted, ranks) ? 1 : 0;
        return n;
    };
    assert(raised({}, {.gunslinger = 5}) == 0);
    assert(raised({0, 15, 15, 0}, {.gunslinger = 5}) == 2 && raised({0, 0, 15, 0}, {.gunslinger = 5}) == 1);
    assert(raised({0, 0, 0, 21}, {.heavy = 5}) == 1 && raised({0, 0, 0, 18}, {.heavy = 4}) == 2);
    assert(raised({23, 0, 0, 0}, {.sniper = 3}) == 1);

    assert(MoveScale(commando, {.commando = 2}) == 0.9 && MoveScale(commando, {.commando = 5}) == 0.8);
    assert(MoveScale(rifle, {.steadyAim = 2}) == 0.6 && MoveScale(Weapon{.shotgun = true}, {.steadyAim = 2}) == 1.0);
    assert(SettleScale(scoped, {.sniper = 1}) == 0.5 && SettleScale(rifle, {.sniper = 3}) == 1.0);

    const auto near = [](double a, double b) { return std::abs(a - b) < 1e-9; };
    assert(near(Bonus(rifle, {}, Part::Head, true, 0.5), 0.0));
    assert(near(Bonus(rifle, {.awareness = 2}, Part::Torso, false, 0.5), 0.025));
    assert(near(Bonus(rifle, {.concentrated = 2}, Part::Torso, true, 0.5), 0.10));
    assert(near(Bonus(rifle, {.concentrated = 3}, Part::Torso, false, 0.5), 0.0));
    assert(near(Bonus(scoped, {.sniper = 3, .killshot = true}, Part::Head, false, 0.3), 0.45));
    assert(near(Bonus(scoped, {.sniper = 3, .killshot = true}, Part::Torso, false, 0.3), 0.0));

    Focus focus;
    for (int i = 0; i < 29; ++i) focus.Step(7, Part::Arm, true, 0.1);
    assert(!focus.Ready());
    focus.Step(7, Part::Arm, true, 0.2);
    assert(focus.Ready());
    focus.Step(7, Part::Leg, true, 0.1);
    assert(!focus.Ready());
    for (int i = 0; i < 40; ++i) focus.Step(7, Part::Leg, true, 0.1);
    focus.Step(8, Part::Leg, true, 0.1);
    assert(!focus.Ready());
    for (int i = 0; i < 40; ++i) focus.Step(8, Part::Leg, true, 0.1);
    focus.Step(8, Part::Leg, false, 0.1);
    assert(!focus.Ready());

    std::puts("perk tests passed");
}
