#include <cassert>
#include "../src/AccuracyCore.h"
#include <cstdio>
#include <cstdlib>
#include <string_view>

using namespace Scintilla::Accuracy;
#define CHECK(x) do { if (!(x)) { std::printf("failed: %s (line %d)\n", #x, __LINE__); std::exit(1); } } while (0)

int main() {
    constexpr double unitsPerMeter = 70, man = 28;
    auto chance = [&](Conditions c, int pellets = 1) {
        return HitChance(SpreadRadius(ConeDegrees(c), c.meters * unitsPerMeter), man, pellets);
    };
    auto gun = [](std::string_view type, double meters) { Conditions c; c.type = type; c.meters = meters; return c; };

    // The cone does not care how far the target is, until a gun is out of its element.
    CHECK(ConeDegrees(gun("rifle", 5)) == ConeDegrees(gun("rifle", 30)));
    // So the same gun hits a near target more often than a far one.
    CHECK(chance(gun("rifle", 8)) > chance(gun("rifle", 18)) && chance(gun("rifle", 18)) > chance(gun("rifle", 38)));
    // Up close the shotgun beats the scope; far off it is the other way round.
    CHECK(chance(gun("shotgun", 8), 8) > chance(gun("marksman", 8)));
    CHECK(chance(gun("marksman", 38)) > chance(gun("rifle", 38)) && chance(gun("rifle", 38)) > chance(gun("pistol", 38)));
    CHECK(chance(gun("marksman", 38)) > chance(gun("shotgun", 38), 8));
    CHECK(ConeDegrees(gun("shotgun", 30)) > ConeDegrees(gun("shotgun", 8)));
    CHECK(ConeDegrees(gun("marksman", 3)) > ConeDegrees(gun("marksman", 30)));
    // More pellets, more likely that one lands.
    CHECK(HitChance(100, 28, 8) > HitChance(100, 28, 1));
    CHECK(std::abs(HitChance(56, 28) - 0.5) < 1e-9);
    CHECK(HitChance(10, 28) == kBestChance && HitChance(1e9, 28) == 0.01);
    CHECK(std::abs(HitChance(LeastRadius(28), 28) - kBestChance) < 1e-9);
    // A new character misses a lot unless everything is in their favour; a veteran does far better.
    auto rookie = gun("pistol", 8);
    CHECK(chance(rookie) < 0.65);
    auto steady = rookie; steady.crouched = true; steady.aimSeconds = 3;
    CHECK(chance(steady) > 0.9);
    auto far = gun("pistol", 18); far.crouched = true; far.aimSeconds = 3;
    CHECK(chance(far) < 0.5);
    auto veteran = far; veteran.perkRank = 5; veteran.level = 50; veteran.perception = 9;
    CHECK(chance(veteran) > chance(far) && chance(veteran) < 0.9);  // perks no longer add accuracy of their own
    auto handy = far; handy.rangeScale = 1.5; CHECK(chance(handy) > chance(far));

    const Conditions c = gun("pistol", 18);
    auto with = [&](auto change) { Conditions d = c; change(d); return ConeDegrees(d); };
    const double base = ConeDegrees(c);
    CHECK(with([](auto& d) { d.targetSpeed = 4; }) > base);
    CHECK(with([](auto& d) { d.playerSpeed = 4; }) > base);
    CHECK(with([](auto& d) { d.crouched = true; }) < base);
    CHECK(with([](auto& d) { d.aimSeconds = 3; }) < base);
    CHECK(with([](auto& d) { d.perkRank = 3; }) == base);  // rank only settles the aim sooner
    CHECK(with([](auto& d) { d.perception = 9; }) < base);
    CHECK(with([](auto& d) { d.level = 20; }) < base);
    CHECK(with([](auto& d) { d.sightedCone = 3; }) > base);
    CHECK(SettleSeconds(5) < SettleSeconds(0));
    CHECK(chance(c) < 0.3);
    CHECK(with([](auto& d) { d.aimSeconds = 1; d.settleScale = 0.5; }) < with([](auto& d) { d.aimSeconds = 1; }));
    CHECK(with([](auto& d) { d.playerSpeed = 4; d.moveScale = 0.6; }) < with([](auto& d) { d.playerSpeed = 4; }));
    CHECK(with([](auto& d) { d.rangeScale = 1.25; }) < base);
    for (const int pellets : {1, 8}) CHECK(std::abs(HitChance(CircleFor(0.4, 28, pellets), 28, pellets) - 0.4) < 1e-9);
    CHECK(std::string_view(RangeName(3)) == "very close" && std::string_view(RangeName(40)) == "long");
    {
        // The icons: only what is making a difference, and which way.
        const auto sign = [](const Scintilla::Accuracy::Conditions& c, std::string_view name) {
            for (const auto& f : Scintilla::Accuracy::Factors(c))
                if (name == f.name) return f.sign;
            return 0;
        };
        Scintilla::Accuracy::Conditions c;
        c.meters = 25;
        c.aimSeconds = 5;
        assert(sign(c, "target") == 1 && sign(c, "move") == 1 && sign(c, "aim") == 1);
        assert(sign(c, "crouch") == 0 && sign(c, "range") == 0 && sign(c, "scope") == 0 && sign(c, "gun") == 0);
        c.targetSpeed = c.playerSpeed = 4;
        c.aimSeconds = 0;
        c.crouched = true;
        c.meters = 80;
        assert(sign(c, "target") == -1 && sign(c, "move") == -1 && sign(c, "aim") == -1);
        assert(sign(c, "crouch") == 1 && sign(c, "range") == -1);
        c.type = "marksman";
        assert(sign(c, "scope") == 1 && sign(c, "range") == 0);
        c.meters = 5;
        assert(sign(c, "scope") == -1);
        c.meters = 15;
        assert(sign(c, "scope") == 0);
        c.sightedCone = 0.3;
        assert(sign(c, "gun") == 1);
        c.sightedCone = 2.0;
        assert(sign(c, "gun") == -1);
    }
    {
        // Expanded icons: the base and each part add up to the chance shown, each with its arrow's sign.
        using namespace Scintilla::Accuracy;
        for (const char* type : {"rifle", "pistol", "marksman", "shotgun"})
            for (double meters : {3.0, 15.0, 30.0, 80.0})
                for (double speed : {0.0, 2.0, 4.0})
                    for (double aim : {0.0, 5.0}) {
                        Conditions c;
                        c.type = type;
                        c.meters = meters;
                        c.targetSpeed = c.playerSpeed = speed;
                        c.aimSeconds = aim;
                        c.crouched = aim > 0;
                        const auto percent = [&](double cone) {
                            const double r = SpreadRadius(std::clamp(cone, 0.2, 25.0), meters * 70);
                            return std::lround(HitChance(std::max(r, LeastRadius(28)), 28) * 100);
                        };
                        auto factors = Factors(c);
                        int total = Breakdown(RawDegrees(c), factors, percent);
                        for (const auto& f : factors) {
                            assert(f.delta * f.sign >= 0);
                            total += f.delta;
                        }
                        assert(total == percent(RawDegrees(c)));
                    }
    }
    std::puts("accuracy tests passed");
}
