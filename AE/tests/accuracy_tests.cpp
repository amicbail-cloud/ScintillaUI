#include "../src/AccuracyCore.h"
#include <cstdio>
#include <cstdlib>

using namespace Scintilla::Accuracy;
#define CHECK(x) do { if (!(x)) { std::printf("failed: %s (line %d)\n", #x, __LINE__); std::exit(1); } } while (0)

int main() {
    Conditions c;
    const double base = HitChance(c);
    CHECK(base > 0.35 && base < 0.45);  // a new character misses more than they hit
    {
        Conditions settled = c;
        settled.crouched = true; settled.aimSeconds = 3;
        CHECK(HitChance(settled) > 0.75 && HitChance(settled) < 0.9);
        Conditions veteran = c;
        veteran.level = 40; veteran.perkRank = 4;
        CHECK(HitChance(veteran) > 0.85);
        CHECK(SettleSeconds(5) < SettleSeconds(0));
        for (double m = 1; m < 150; m += 1)  // no jumps anywhere along the range
            CHECK(std::abs(RangeBand("shotgun", m).chance - RangeBand("shotgun", m + 1).chance) < 0.05);
    }

    auto with = [&](auto change) { Conditions d = c; change(d); return HitChance(d); };
    CHECK(with([](auto& d) { d.targetSpeed = 4; }) < base);
    CHECK(with([](auto& d) { d.playerSpeed = 4; }) < base);
    CHECK(with([](auto& d) { d.meters = 80; }) < base);
    CHECK(with([](auto& d) { d.meters = 10; }) > base);
    CHECK(with([](auto& d) { d.crouched = true; }) > base);
    CHECK(with([](auto& d) { d.aimSeconds = 3; }) > base);
    CHECK(with([](auto& d) { d.perkRank = 3; }) > base);
    CHECK(with([](auto& d) { d.perception = 9; }) > base);
    CHECK(with([](auto& d) { d.level = 20; }) > base);
    CHECK(with([](auto& d) { d.sightedCone = 3; }) < base);
    CHECK(with([](auto& d) { d.meters = 1; d.crouched = true; d.perkRank = 5; d.level = 50; }) == 1.0);
    CHECK(with([](auto& d) { d.meters = 500; d.playerSpeed = 9; d.targetSpeed = 9; }) >= 0.05);

    // Up close the shotgun is best and the scope worst; far off it is the other way round.
    auto chance = [](const char* type, double m) { return RangeBand(type, m).chance; };
    CHECK(chance("shotgun", 3) > chance("pistol", 3) && chance("pistol", 3) > chance("rifle", 3));
    CHECK(chance("rifle", 3) > chance("marksman", 3));
    CHECK(chance("marksman", 45) > chance("rifle", 45) && chance("rifle", 45) > chance("pistol", 45));
    CHECK(chance("pistol", 45) > chance("shotgun", 45));
    CHECK(chance("shotgun", 3) > chance("shotgun", 30) && chance("marksman", 45) > chance("marksman", 3));
    CHECK(chance("pistol", 2) >= chance("pistol", 10));

    // A quarter of the chance means twice the radius.
    CHECK(std::abs(SpreadRadius(0.25, 20) - 40) < 1e-9);
    CHECK(ConeDegrees(20, 700) < ConeDegrees(20, 70));
    std::puts("accuracy tests passed");
}
