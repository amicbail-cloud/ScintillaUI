#include "../instinct/src/AccuracyCore.h"
#include <cstdio>
#include <cstdlib>
#include <string_view>

using namespace Scintilla::Accuracy;
#define CHECK(x) do { if (!(x)) { std::printf("failed: %s (line %d)\n", #x, __LINE__); std::exit(1); } } while (0)

int main() {
    const auto near = [](double a, double b) { return std::abs(a - b) < 1e-9; };
    const auto pct = [](const Conditions& c, double points = 0) { return std::lround(Chance(c, points) * 100); };
    // A character of each level as in the worked examples: the gun gives 12 to 22 points, Perception runs 5 to 10.
    const auto of = [](std::string_view type, double meters, int level, int perk, double gunPoints) {
        Conditions c;
        c.type = type; c.meters = meters; c.level = level; c.perkRank = perk;
        c.perception = level == 1 ? 5 : 5 + level / 10;
        c.sightedCone = (2.2 - gunPoints / 25.0 * 1.6) * (type == "shotgun" ? 12 : 1);
        return c;
    };
    CHECK(Scintilla::tuning.ptsBasic + Scintilla::tuning.ptsGun + Scintilla::tuning.ptsPerk + Scintilla::tuning.ptsPer + Scintilla::tuning.ptsLevel == 100);

    // The bar.
    auto c = of("rifle", 20, 1, 0, 12);
    CHECK(near(Built(c), 0.53) && pct(c) == 53);
    c = of("rifle", 20, 50, 5, 22);
    CHECK(near(Built(c), 0.97) && pct(c) == 95);
    CHECK(near(GunPoints(of("shotgun", 5, 1, 0, 20)), 20));
    c.sightedCone = -1; CHECK(GunPoints(c) == 15);
    c.sightedCone = 9; CHECK(near(GunPoints(c), 7.5));
    c.sightedCone = 0; CHECK(near(GunPoints(c), 25));

    // Sweet spots, how they widen, and scopes on any gun.
    CHECK(SweetSpot("shotgun").to == 8 && SweetSpot("pistol").to == 15 && SweetSpot("automatic").to == 20
        && SweetSpot("heavy").to == 25 && SweetSpot("launcher").to == 25 && SweetSpot("rifle").to == 35);
    c = of("rifle", 10, 50, 5, 22); c.perkWiden = 0.4;
    CHECK(std::floor(Reach(c)) == 57);
    c = of("pistol", 10, 50, 5, 22); c.perkWiden = 0.5;
    CHECK(std::lround(Reach(c)) == 26);
    CHECK(near(ScopeReach(0), 1) && near(ScopeReach(2), 1.15) && near(ScopeReach(4), 1.4) && near(ScopeReach(6), 1.6)
        && near(ScopeReach(10), 2.0));
    c = of("pistol", 10, 1, 0, 12); c.scope = 4; CHECK(near(Reach(c), 21));
    c = of("rifle", 70, 1, 0, 12); CHECK(near(InRange(c), std::pow(0.5, 1.1)));
    c = of("shotgun", 16, 1, 0, 12); CHECK(InRange(c) < 0.3);
    c = of("rifle", 8, 1, 0, 12); c.barrel = 2; CHECK(near(Reach(c), 45.5));  // held to 30%

    // Close range, and breath through a scope.
    CHECK(CloseUp(of("rifle", 8.7, 1, 0, 12)) && !CloseUp(of("rifle", 9, 1, 0, 12)));
    c = of("rifle", 30, 1, 0, 12); c.scope = 4; c.breath = true;
    CHECK(near(Breath(c), 1.15));
    c.meters = 8; CHECK(near(Breath(c), 1.15));
    c.meters = 4; CHECK(near(Breath(c), 1.0));
    c.meters = 0; CHECK(near(Breath(c), 0.85));
    c.scope = 0; CHECK(near(Breath(c), 1.0));

    // Moving: you, and the target across the view.
    c = of("rifle", 20, 1, 0, 12);
    CHECK(Moving(c) == 0);
    c.playerSpeed = 1.6; CHECK(near(Moving(c), 0.15));
    c.playerSpeed = 4; CHECK(near(Moving(c), 0.40));
    c.moveScale = 0.6; CHECK(near(Moving(c), 0.24));
    c = of("rifle", 20, 1, 0, 12); c.jumping = true; CHECK(near(Moving(c), 0.40));
    c = of("rifle", 20, 1, 0, 12); c.across = 4; CHECK(near(Across(c), 0.70));
    c.tight = 1; CHECK(near(Across(c), 0.85));

    // Tight space by gun, and the 30% cap on the three stances.
    for (const auto& [type, most] : {std::pair<const char*, double>{"shotgun", 0.15}, {"pistol", 0.15},
             {"automatic", 0.10}, {"rifle", 0.0}, {"heavy", 0.0}, {"launcher", 0.0}}) {
        c = of(type, 5, 1, 0, 12); c.tight = 1; CHECK(near(TightBonus(c), most));
    }
    c = of("shotgun", 5, 1, 0, 12); c.crouched = c.braced = true; c.tight = 1;
    auto s = StanceOf(c);
    CHECK(near(s.crouch * s.braced * s.tight, 1.30) && s.crouch > 1.05);

    // Settling and shots.
    CHECK(SettleSeconds("pistol", 0) == 2 && SettleSeconds("shotgun", 0) == 2 && SettleSeconds("rifle", 0) == 3);
    CHECK(near(SettleSeconds("rifle", 5), 1.5));
    CHECK(near(Unsettle(1.0, 1.0, 2.0, 0, 1.0), 0.5));
    CHECK(near(Unsettle(0.0, 0.0, 2.0, 1, 1.0), 7.0 / 30));
    CHECK(near(Unsettle(0.0, 0.0, 2.0, 1, 0.8), 0.8 * 7.0 / 30));
    CHECK(near(Unsettle(0.9, 0.0, 2.0, 5, 1.0), 1.0));
    c = of("rifle", 20, 1, 0, 12); c.unsettled = 1; CHECK(pct(c) == 37);

    // The worked examples at Level 1: pistol walking with a runner crossing, shotgun in a corridor, automatic
    // mid-burst on a super mutant, and a scoped headshot.
    c = of("pistol", 6, 1, 0, 12); c.playerSpeed = 1.6; c.across = 4; CHECK(pct(c) == 32);
    c = of("shotgun", 5, 1, 0, 12); c.tight = 1; CHECK(pct(c) == 61);
    c = of("automatic", 30, 1, 0, 12); c.crouched = true; c.unsettled = 2 * PerShot(); c.size = 1.1; CHECK(pct(c) == 34);
    c = of("rifle", 60, 1, 0, 12); c.part = 0.5; c.scope = 4; c.breath = true; c.crouched = true; c.state.unaware = true;
    CHECK(pct(c) == 32);
    c.level = 30; c.perception = 8; c.perkRank = 3; c.perkWiden = 0.24; c.sightedCone = 2.2 - 19 / 25.0 * 1.6;
    CHECK(pct(c, 0.25) >= 85 && pct(c, 0.25) <= 87);

    // Cover takes a fifth off what is shown but leaves the spread alone.
    c = of("rifle", 20, 1, 0, 12); c.cover = true;
    CHECK(near(Aim(c), 0.53) && near(Chance(c), 0.424));

    // The target: only the biggest state, size by creature, part by the game's figures.
    CHECK(near(StateBonus({.down = true, .unaware = true, .busy = true}), 0.20));
    CHECK(near(StateBonus({.unaware = true, .busy = true}), 0.15));
    CHECK(near(StateBonus({.busy = true, .held = true}), 0.15) && near(StateBonus({.busy = true}), 0.10));
    CHECK(SizeOf("BloatflyRace") == 0.75 && SizeOf("RadRoachRace") == 0.75 && SizeOf("MoleratRace") == 0.85);
    CHECK(SizeOf("ViciousDogRace") == 0.85 && SizeOf("TurretTripodRace") == 0.85 && SizeOf("HumanRace") == 1.0);
    CHECK(SizeOf("SuperMutantRace") == 1.10 && SizeOf("SupermutantBehemothRace") == 1.20 && SizeOf("DeathclawRace") == 1.2);
    CHECK(SizeOf("DogmeatRace") == 1.0 && SizeOf("MirelurkQueenRace") == 1.2 && SizeOf("MirelurkRace") == 1.0);
    CHECK(near(PartShare(30, 60), 0.5) && near(PartShare(45, 60), 0.75) && near(PartShare(70, 60), 1.0)
        && PartShare(0, 60) == 1.0);

    // Carried and taken.
    c = of("rifle", 20, 1, 0, 12); c.stalker = true; CHECK(pct(c) == 95);
    c = of("rifle", 20, 1, 0, 12); c.vatsEnhanced = true; CHECK(pct(c) == 70);
    c = of("rifle", 20, 1, 0, 12); c.mentats = true; CHECK(pct(c) == 58);
    c = of("rifle", 20, 1, 0, 12); c.crippledArms = 2; CHECK(pct(c) == 30);

    // The cone gives back the chance it was made for, for a shot or for one pellet.
    CHECK(near(HitChance(CircleFor(0.4, 28), 28), 0.4) && HitChance(10, 28) == BestChance() && HitChance(1e9, 28) == 0.01);

    // Base and parts always add up to what is shown.
    const auto percent = [](double chance) { return static_cast<int>(std::lround(chance * 100)); };
    for (const char* type : {"rifle", "pistol", "shotgun", "automatic", "heavy", "launcher"})
        for (const double meters : {2.0, 15.0, 30.0, 80.0})
            for (const double speed : {0.0, 1.6, 4.0})
                for (const double cone : {-1.0, 0.0, 0.9, 2.0})
                    for (const double points : {0.0, 0.25})
                        for (const bool odd : {false, true}) {
                            Conditions d;
                            d.type = type; d.meters = meters; d.playerSpeed = d.across = speed; d.sightedCone = cone;
                            d.level = 30; d.size = odd ? 0.75 : 1.2; d.part = odd ? 0.5 : 1; d.cover = odd;
                            d.crouched = d.braced = odd; d.tight = odd ? 1 : 0; d.scope = odd ? 4 : 0;
                            d.breath = odd; d.unsettled = speed > 0 ? 0.5 : 0; d.state.busy = !odd;
                            std::vector<Factor> factors;
                            const Points perks[] = {{"focus", points / 2}, {"killshot", points / 2}, {"aware", 0}};
                            int total = Breakdown(d, factors, perks, percent);
                            CHECK(total == static_cast<int>(std::lround(percent(std::min(Built(d), BestChance())))));
                            for (const auto& f : factors) {
                                CHECK(f.delta * f.sign >= 0);
                                total += f.delta;
                            }
                            const int shown = static_cast<int>(std::lround(percent(Aim(d, points)) * (d.cover ? 0.8 : 1.0)));
                            CHECK(total == shown);
                        }
    // Each condition has a name of its own on screen.
    {
        Conditions d = of("rifle", 10, 2, 0, 12);
        d.size = 0.75; d.part = 0.5; d.partName = "head"; d.playerSpeed = 1.6; d.scope = 4; d.breath = true; d.meters = 2;
        const Points perks[] = {{"sniper", 0.25}, {"killshot", 0.0}};
        std::vector<Factor> factors;
        Breakdown(d, factors, perks, percent);
        const auto has = [&](const char* name) {
            return std::ranges::any_of(factors, [&](const Factor& f) { return std::string_view(f.name) == name; });
        };
        CHECK(has("small") && has("head") && has("walk") && has("bclose") && has("sniper") && has("sweet") && has("still"));
        CHECK(!has("killshot") && !has("gun") && !has("perk") && !has("range") && !has("far"));
        d.meters = 500; d.playerSpeed = 4; d.size = 1.2;
        Breakdown(d, factors, perks, percent);
        CHECK(has("far") && has("run") && has("large") && has("breath") && !has("sweet"));
    }
    std::puts("accuracy tests passed");
}
