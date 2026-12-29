#include "../instinct/src/AccuracyCore.h"
#include <cstdio>
#include <cstdlib>
#include <string_view>

using namespace Scintilla::Accuracy;
#define CHECK(x) do { if (!(x)) { std::printf("failed: %s (line %d)\n", #x, __LINE__); std::exit(1); } } while (0)

int main() {
    // A new character (level 1, Perception 5, no perk) with a stock 10mm, aim settled, standing, the target still.
    auto gun = [](std::string_view type, double meters) {
        Conditions c; c.type = type; c.meters = meters; c.aimSeconds = 3; c.sightedCone = 1.4; return c;
    };
    const auto pct = [](const Conditions& c) { return std::lround(Chance(c) * 100); };
    CHECK(kGunPoints + kAimPoints + kStillPoints + kCrouchPoints + kLevelPoints + kPerceptionPoints + kPerkPoints == 100);
    CHECK(pct(gun("pistol", 8)) == 46);

    // What the player brings. A pipe pistol never gets a maxed character there; a tight gun does, up to the cap.
    auto c = gun("pistol", 8);
    c.sightedCone = 1.6; CHECK(pct(c) == 42);
    c.level = 50; c.perception = 10; c.perkRank = 5; c.crouched = true; CHECK(pct(c) == 81);
    c.perception = 15; CHECK(pct(c) == 81);
    c.sightedCone = 0.5; CHECK(pct(c) == 95);
    c.sightedCone = 0; CHECK(GunPoints(c) == kGunPoints);  // through a scope
    c.sightedCone = 9; CHECK(std::abs(GunPoints(c) - 9) < 0.001);
    c.type = "shotgun"; c.sightedCone = 10.8; CHECK(GunPoints(c) > 24 && GunPoints(c) < 25);
    c = gun("pistol", 8); c.aimSeconds = 0; CHECK(pct(c) == 31);
    c = gun("pistol", 8); c.playerSpeed = 4; CHECK(pct(c) == 36);
    c.moveScale = 0.6; CHECK(pct(c) == 40);
    CHECK(SettleSeconds(5) < SettleSeconds(0));

    // What the shot takes away from the whole bar.
    c = gun("rifle", 70); CHECK(pct(c) == 21);
    c = gun("pistol", 8); c.targetSpeed = 4; CHECK(pct(c) == 31);
    c = gun("pistol", 8); c.size = 0.4; CHECK(pct(c) == 18);
    c.size = 2; CHECK(pct(c) == 71);
    CHECK(InRange(gun("shotgun", 3)) == 1 && InRange(gun("shotgun", 15)) < 0.4 && InRange(gun("marksman", 8)) < 0.6);
    CHECK(std::string_view(RangeName(3)) == "very close" && std::string_view(RangeName(40)) == "long");

    // Level, Perception and the weapon perk widen the span.
    c = gun("rifle", 50);
    const auto narrow = InRange(c);
    c.level = 50; CHECK(Widening(c) > 1.14 && InRange(c) > narrow);
    c.perception = 9; c.perkWiden = 0.4; CHECK(std::abs(Widening(c) - 1.627) < 0.001 && InRange(c) == 1);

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
    c.sightedCone = 0.6; CHECK(sign(c, "gun") == 1);
    c.sightedCone = 1.8; CHECK(sign(c, "gun") == -1);

    const auto percent = [](double chance) { return std::lround(chance * 100); };
    for (const char* type : {"rifle", "pistol", "marksman", "shotgun", "automatic", "heavy"})
        for (const double meters : {2.0, 15.0, 30.0, 80.0})
            for (const double speed : {0.0, 0.4, 2.0, 4.0})
                for (const double aim : {0.0, 2.8, 5.0})
                    for (const double cone : {-1.0, 0.0, 0.6, 2.0}) {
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
