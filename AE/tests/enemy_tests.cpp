#include "EnemyCore.h"
#include <cstdio>
#include <string>

using namespace Scintilla::Enemy;
static int failed = 0, passed = 0;
#define CHECK(x) do { if (x) ++passed; else { ++failed; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

static Doing As(int combat, bool onPlayer = true, int sit = 0, double speed = 0) {
    Facts f;
    f.combat = combat;
    f.inCombat = combat > 0;
    f.onPlayer = onPlayer;
    f.sit = sit;
    f.speed = speed;
    return Describe(f);
}

int main(int argc, char** argv) {
    CHECK(std::string(Bravery(1).word) == "Cautious");
    CHECK(std::string(Aggression(3).word) == "Frenzied");
    CHECK(std::string(Assistance(2).word) == "Friends and allies");
    CHECK(!Bravery(5).word && !Aggression(-1).word && !Assistance(3).word);

    CHECK(As(1).title == "FIGHTING YOU" && As(2).title == "SEARCHING FOR YOU" && As(2, false).title == "SEARCHING");
    CHECK(As(0).title == "STANDING" && As(0, true, 0, 100).title == "WALKING" && As(0, true, 0, 400).title == "RUNNING");
    CHECK(As(0, true, 7).title == "ASLEEP" && As(0, true, 3).title == "SITTING" && As(1, true, 7).title == "FIGHTING YOU");
    Facts other;
    other.combat = 1;
    other.inCombat = true;
    other.foe = "Brahmin";
    CHECK(Describe(other).title == "FIGHTING BRAHMIN");
    Facts untold;
    untold.inCombat = true;
    CHECK(Describe(untold).title == "IN COMBAT");
    untold.down = true;
    CHECK(Describe(untold).title == "DOWN");

    CHECK(Clock(0) == "0:00" && Clock(14.9) == "0:14" && Clock(400) == "6:40" && Clock(-3) == "0:00");
    CHECK(RoutineEnd(22, 0, 480) == std::optional<std::string>("06:00"));
    CHECK(RoutineEnd(8, -1, 90) == std::optional<std::string>("09:30"));
    CHECK(!RoutineEnd(-1, 0, 60) && !RoutineEnd(8, 0, 0) && !RoutineEnd(0, 0, 1440));

    Watch watch;
    double t = 0;
    const auto run = [&](const Doing& doing, double seconds) {
        Watch::Since out;
        for (int i = 0; i < static_cast<int>(seconds / 0.2 + 0.5); ++i) out = watch.Note(1, doing, t += 0.2);
        return out;
    };
    auto since = run(As(0), 4);
    CHECK(!since.fromStart && since.seconds > 3.5);
    CHECK(!watch.TypicalSearch());
    since = run(As(1), 2);
    CHECK(since.fromStart && since.seconds < 2.1);
    run(As(2), 20);
    run(As(0), 1);
    CHECK(watch.TypicalSearch() && std::abs(*watch.TypicalSearch() - 20.0) < 0.5);
    run(As(2), 10);
    run(As(1), 1);  // found again: not a search given up
    CHECK(std::abs(*watch.TypicalSearch() - 20.0) < 0.5);
    t += 30;  // out of sight of the mod: counting starts again
    since = watch.Note(1, As(1), t);
    CHECK(!since.fromStart && since.seconds == 0);

    const double aspect = 16.0 / 10.0;
    const Shape ahead{7, .5, .7, .5, .3, .04, 500}, nearer{8, .51, .8, .51, .2, .06, 200}, aside{9, .8, .7, .8, .3, .04, 50};
    CHECK(Crosshair({ahead, aside}, aspect) == std::optional<std::uint32_t>(7));
    CHECK(Crosshair({ahead, nearer}, aspect) == std::optional<std::uint32_t>(8));
    CHECK(!Crosshair({aside}, aspect) && !Crosshair({}, aspect));

    Card card;
    card.name = "Raider \"Big\" Sal";
    card.sub = "Level 12 · Human · Pipe rifle";
    card.title = "SEARCHING FOR YOU";
    card.since = "for 0:14";
    card.note = "No clear line to you";
    card.left = "gives up in about 0:20";
    card.kind = Kind::Search;
    card.locked = true;
    card.meters = 18;
    card.health = 62;
    card.maxHealth = 110;
    card.limbs = {{"Head", 100}, {"Body", 100}, {"L arm", 100}, {"R arm", 0}, {"L leg", 100}, {"R leg", 74}};
    card.resists = {{"Damage", 30}, {"Energy", 10}, {"Rads", 0}, {"Poison", 0}};
    card.special = {{"STR", 5}, {"PER", 4}, {"END", 5}, {"CHA", 2}, {"INT", 3}, {"AGI", 5}, {"LCK", 3}};
    card.temper = {{"Bravery", "Cautious", Bravery(1).means}, {"Aggression", "Very aggressive", Aggression(2).means},
        {"Backs up", "Friends and allies", Assistance(2).means}};
    const std::string json = Json(card);
    CHECK(json.find("\\\"Big\\\"") != std::string::npos && json.find("\"kind\":\"search\"") != std::string::npos);
    if (argc > 1) std::printf("%s\n", json.c_str());
    else std::printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
