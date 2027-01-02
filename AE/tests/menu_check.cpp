// Prints the figures' table, then random shots under random figures, for menu_check.js to work out the same way the
// menu does. Any difference means the menu would show a chance the game does not give.
#include <cstdio>
#include <random>
#include "AccuracyCore.h"
#include "MenuCore.h"
using namespace Scintilla::Accuracy;

int main() {
    using Scintilla::tuning;
    // The ini writer the menu saves with.
    const auto merged = Scintilla::Menu::MergeMain("[Other]\r\nbA=1\r\n[Main]\r\nbA=1\r\niB=5 ; note\r\n[Last]\r\nx=2", {{"iB", 7}, {"iC", 9}});
    if (merged != "[Other]\r\nbA=1\r\n[Main]\r\nbA=1\r\niB=7\r\niC=9\r\n[Last]\r\nx=2\r\n") { std::fprintf(stderr, "merge: %s", merged.c_str()); return 1; }
    if (Scintilla::Menu::MergeMain("", {{"bA", 0}}) != "[Main]\r\nbA=0\r\n") { std::fprintf(stderr, "merge into nothing\n"); return 1; }

    std::printf("{");
    const char* comma = "";
    Scintilla::EachTuning(tuning, [&](const char* name, int&, int def, int lo, int hi) {
        std::printf("%s\"%s\":[%d,%d,%d]", comma, name, def, lo, hi);
        comma = ",";
    });
    std::printf("}\n");

    std::mt19937 g(7);
    auto pick = [&](auto... v) { double a[] = {double(v)...}; return a[g() % (sizeof...(v))]; };
    const char* types[] = {"rifle", "pistol", "automatic", "shotgun", "heavy"};
    for (int n = 0; n < 20000; ++n) {
        tuning = {};
        if (n % 2)  // half as designed, half with every figure moved
            Scintilla::EachTuning(tuning, [&](const char*, int& value, int, int lo, int hi) { value = lo + static_cast<int>(g() % (hi - lo + 1)); });
        Conditions c;
        const int t = g() % 5;
        c.type = types[t];
        c.meters = pick(2, 5, 8, 14, 22, 36, 60, 120); c.level = 1 + g() % 60; c.perception = 1 + g() % 15; c.perkRank = g() % 6;
        c.sightedCone = pick(-1, 0.6, 1.0, 1.7, 7.2, 12); c.perkWiden = pick(0, 0.08, 0.25, 0.5); c.scope = pick(0, 2, 4, 6, 10);
        c.playerSpeed = pick(0, 0.8, 1.8, 2.8, 4); c.jumping = g() % 7 == 0; c.crouched = g() % 2; c.braced = g() % 2;
        c.tight = pick(0, 0.5, 1); c.crippledArms = g() % 3; c.unsettled = pick(0, 0.4, 1); c.breath = g() % 2;
        c.across = pick(0, 1.5, 3.5); c.cover = g() % 3 == 0;
        c.state.down = g() % 5 == 0; c.state.unaware = g() % 4 == 0; c.state.busy = g() % 3 == 0;
        c.size = pick(1, 0.75, 0.85, 1.1, 1.2); c.part = pick(1, 0.6, 0.65, 0.75);
        c.vatsEnhanced = g() % 6 == 0; c.stalker = g() % 6 == 0; c.mentats = g() % 5 == 0;

        struct Perk { const char* name; double points; };
        std::vector<Factor> f;
        const std::vector<Perk> perks;
        const auto percent = [](double x) { return static_cast<int>(std::lround(std::min(x, BestChance()) * 100)); };
        const int base = Breakdown(c, f, perks, percent);
        const int shown = static_cast<int>(std::lround(percent(Aim(c)) * (c.cover ? CoverShare() : 1.0)));
        int sum = base;
        for (const auto& x : f) sum += x.delta;

        std::printf("{\"T\":{");
        comma = "";
        Scintilla::EachTuning(tuning, [&](const char* name, int& value, int, int, int) { std::printf("%s\"%s\":%d", comma, name, value); comma = ","; });
        const auto b = [](bool v) { return v ? "true" : "false"; };
        std::printf("},\"type\":\"%s\",\"meters\":%g,\"level\":%d,\"perception\":%g,\"perkRank\":%d,\"sightedCone\":%g,\"perkWiden\":%g,"
            "\"barrel\":1,\"scope\":%g,\"playerSpeed\":%g,\"jumping\":%s,\"sprinting\":false,\"moveScale\":1,\"crouched\":%s,"
            "\"braced\":%s,\"tight\":%g,\"crippledArms\":%d,\"unsettled\":%g,\"breath\":%s,\"across\":%g,\"cover\":%s,"
            "\"state\":{\"down\":%s,\"unaware\":%s,\"busy\":%s},\"size\":%g,\"part\":%g,\"vats\":%s,\"stalker\":%s,\"mentats\":%s,"
            "\"_built\":%.12f,\"_chance\":%d,\"_base\":%d,\"_sum\":%d}\n",
            types[t], c.meters, c.level, c.perception, c.perkRank, c.sightedCone, c.perkWiden, c.scope, c.playerSpeed,
            b(c.jumping), b(c.crouched), b(c.braced), c.tight, c.crippledArms, c.unsettled, b(c.breath), c.across, b(c.cover),
            b(c.state.down), b(c.state.unaware), b(c.state.busy), c.size, c.part, b(c.vatsEnhanced), b(c.stalker), b(c.mentats),
            Built(c), shown, base, sum);
    }
}
