#include "../instinct/src/AccuracyCore.h"
#include <cstdio>
#include <cstdlib>
#include <string_view>

using namespace Scintilla::Accuracy;
#define CHECK(x) do { if (!(x)) { std::printf("failed: %s (line %d)\n", #x, __LINE__); std::exit(1); } } while (0)

int main() {
    // A new character with the aim settled, standing, the target still.
    auto gun = [](std::string_view type, double meters) {
        Conditions c; c.type = type; c.meters = meters; c.aimSeconds = 3; return c;
    };
    const auto pct = [](const Conditions& c) { return std::lround(Chance(c) * 100); };

    // The table players are told about: inside each sweet spot, and beyond it.
    CHECK(pct(gun("shotgun", 3)) == 85 && pct(gun("shotgun", 15)) == 27);
    CHECK(pct(gun("pistol", 8)) == 70 && pct(gun("pistol", 25)) == 34);
    CHECK(pct(gun("automatic", 15)) == 60 && pct(gun("automatic", 3)) == 54);
    CHECK(pct(gun("heavy", 25)) == 55 && pct(gun("launcher", 25)) == 55);
    CHECK(pct(gun("rifle", 25)) == 65 && pct(gun("rifle", 70)) == 30);
    CHECK(pct(gun("marksman", 40)) == 65 && pct(gun("marksman", 8)) == 36);
    CHECK(std::string_view(RangeName(3)) == "very close" && std::string_view(RangeName(40)) == "long");

    // Level, Perception and the weapon perk widen the span.
    auto far = gun("rifle", 50);
    const auto rookie = pct(far);
    far.level = 50; CHECK(Widening(far) > 1.14 && pct(far) > rookie);
    far.perception = 9; far.perkWiden = 0.4; CHECK(std::abs(Widening(far) - 1.627) < 0.001 && pct(far) == 82);

    // Penalties cut straight; bonuses close part of the gap and never reach certain.
    auto c = gun("rifle", 25);
    c.aimSeconds = 0; CHECK(pct(c) == 43);
    c = gun("rifle", 25); c.targetSpeed = 4; CHECK(pct(c) == 44);
    c = gun("rifle", 25); c.playerSpeed = 4; CHECK(pct(c) == 38);
    c.moveScale = 0.6; CHECK(pct(c) == 49);
    c = gun("rifle", 25); c.crouched = true; CHECK(pct(c) == 72);
    c.level = 50; c.perception = 15; c.sightedCone = 0.3; CHECK(pct(c) <= 95 && pct(c) > 72);
    c = gun("rifle", 25); c.size = 0.4; CHECK(pct(c) == 26);
    CHECK(SettleSeconds(5) < SettleSeconds(0));

    // The circle gives back the chance it was made for.
    for (const int pellets : {1, 8}) CHECK(std::abs(HitChance(CircleFor(0.4, 28, pellets), 28, pellets) - 0.4) < 1e-9);
    CHECK(HitChance(10, 28) == kBestChance && HitChance(1e9, 28) == 0.01);

    // Icons only for what is making a difference, and the base and parts add up to what is shown.
    const auto sign = [](const Conditions& of, std::string_view name) {
        for (const auto& f : Factors(of))
            if (name == f.name) return f.sign;
        return 0;
    };
    c = gun("rifle", 25);
    CHECK(Factors(c).empty());
    c.targetSpeed = c.playerSpeed = 4; c.aimSeconds = 0; c.crouched = true; c.meters = 80;
    CHECK(sign(c, "target") == -1 && sign(c, "move") == -1 && sign(c, "aim") == -1 && sign(c, "range") == -1);
    CHECK(sign(c, "crouch") == 1);
    c.sightedCone = 0.3; CHECK(sign(c, "gun") == 1);
    c.sightedCone = 2.0; CHECK(sign(c, "gun") == -1);

    const auto percent = [](double chance) { return std::lround(chance * 100); };
    for (const char* type : {"rifle", "pistol", "marksman", "shotgun", "automatic", "heavy"})
        for (const double meters : {2.0, 15.0, 30.0, 80.0})
            for (const double speed : {0.0, 0.4, 2.0, 4.0})
                for (const double aim : {0.0, 2.8, 5.0})
                    for (const double cone : {0.0, 0.3, 2.0}) {
                        Conditions d;
                        d.type = type; d.meters = meters; d.targetSpeed = d.playerSpeed = speed; d.aimSeconds = aim;
                        d.crouched = aim > 0; d.sightedCone = cone; d.level = 30; d.size = speed > 1 ? 0.4 : 1.5;
                        auto factors = Factors(d);
                        int total = Breakdown(d, factors, percent);
                        for (const auto& f : factors) {
                            CHECK(f.delta * f.sign >= 0);
                            total += f.delta;
                        }
                        CHECK(total == percent(Chance(d)));
                    }
    std::puts("accuracy tests passed");
}
