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
        CHECK(HitChance(settled) > 0.75 && HitChance(settled) < 0.85);
        Conditions veteran = c;
        veteran.level = 40; veteran.perkRank = 4;
        CHECK(HitChance(veteran) > 0.85);
        CHECK(SettleSeconds(5) < SettleSeconds(0));
        for (double m = 1; m < 150; m += 1)  // no jumps anywhere along the range
            CHECK(std::abs(RangeBand("rifle", m).factor - RangeBand("rifle", m + 1).factor) < 0.1);
    }

    auto with = [&](auto change) { Conditions d = c; change(d); return HitChance(d); };
    CHECK(with([](auto& d) { d.targetSpeed = 4; }) < base);
    CHECK(with([](auto& d) { d.playerSpeed = 4; }) < base);
    CHECK(with([](auto& d) { d.meters = 80; }) < base);
    CHECK(with([](auto& d) { d.meters = 5; }) > base);
    CHECK(with([](auto& d) { d.crouched = true; }) > base);
    CHECK(with([](auto& d) { d.aimSeconds = 3; }) > base);
    CHECK(with([](auto& d) { d.perkRank = 3; }) > base);
    CHECK(with([](auto& d) { d.perception = 9; }) > base);
    CHECK(with([](auto& d) { d.level = 20; }) > base);
    CHECK(with([](auto& d) { d.sightedCone = 3; }) < base);
    CHECK(with([](auto& d) { d.meters = 80; d.scoped = true; }) > with([](auto& d) { d.meters = 80; }));
    CHECK(with([](auto& d) { d.meters = 1; d.crouched = true; d.perkRank = 5; d.level = 50; }) == 1.0);
    CHECK(with([](auto& d) { d.meters = 500; d.playerSpeed = 9; d.targetSpeed = 9; }) >= 0.05);

    CHECK(RangeBand("shotgun", 20).factor < 1.0);
    CHECK(RangeBand("marksman", 20).factor > 1.0);

    // A quarter of the chance means twice the radius.
    CHECK(std::abs(SpreadRadius(0.25, 20) - 40) < 1e-9);
    CHECK(ConeDegrees(20, 700) < ConeDegrees(20, 70));
    std::puts("accuracy tests passed");
}
