// One World's rules: g++ -std=c++23 -Iinstinct/src tests/world_tests.cpp
#include <cstdio>
#include <cstring>
#include <set>
#include "WorldZones.h"
using namespace Scintilla::World;

static int failed = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); ++failed; } } while (0)

static const Zone& Find(const char* edid) {
    for (const auto& z : kZones) if (std::strcmp(z.edid, edid) == 0) return z;
    std::fprintf(stderr, "no zone %s\n", edid);
    std::exit(1);
}

int main() {
    Settings s;
    std::set<std::uint32_t> ids;
    for (const auto& z : kZones) { ids.insert(z.id); CHECK(z.id < 0x01000000); CHECK(z.step >= -1 && z.step < kStages); }
    CHECK(ids.size() == std::size(kZones));

    // The same seed is the same world; another seed is another.
    int moved = 0;
    for (const auto& z : kZones) {
        CHECK(Decide(z, 7, s).band == Decide(z, 7, s).band);
        moved += Decide(z, 7, s).band != Decide(z, 8, s).band;
    }
    CHECK(moved > 50);

    for (std::uint32_t seed = 1; seed <= 200; ++seed) {
        s = {};
        CHECK(Decide(Find("SanctuaryHillsZone"), seed, s).band == 0);
        CHECK(Decide(Find("GoodneighborZone"), seed, s).band == 0);
        CHECK(Decide(Find("RelayTowerZimonjaZone"), seed, s).band == 0);  // inside the starting corner
        for (const auto& z : kZones) {
            const auto l = Decide(z, seed, s);
            CHECK(l.min >= 1 && l.max >= l.min);
            if (z.quest) CHECK(l.band != 3);
        }
    }

    // The quest ladder, on and off.
    s = {};
    s.ladder = true;
    CHECK(Decide(Find("ConcordZone"), 1, s).min == 1);
    CHECK(Decide(Find("Vault114Zone"), 1, s).min == 12);
    CHECK(Decide(Find("FortHagenZone"), 1, s).min == 20);
    CHECK(Decide(Find("VirgilsLabZone"), 1, s).min == 28);
    CHECK(Decide(Find("GreenetechGeneticsZone"), 1, s).min == 32);
    CHECK(Decide(Find("InstituteConcourseZone"), 1, s).min == 35);
    CHECK(Decide(Find("InstituteReactorZone"), 1, s).min == 40);
    CHECK(Decide(Find("InstituteReactorZone"), 1, s).max == 45);
    for (std::uint32_t seed = 1; seed <= 200; ++seed)
        for (const auto& z : kZones)
            if (z.step < 0 && !z.safe && z.home > s.startRadius && z.stop >= 0 && z.stop <= s.stopRadius) CHECK(Decide(z, seed, s).band != 0);
    s.on = false;  // the ladder alone leaves everywhere else as the game has it
    CHECK(Decide(Find("Vault114Zone"), 1, s).min == 12);
    CHECK(Decide(Find("SanctuaryHillsZone"), 1, s).band == -1);
    s.ladder = false;
    CHECK(Decide(Find("Vault114Zone"), 1, s).band == -1);

    // Odds that do not add up to 100 are scaled, and all nought means Cleared.
    Settings a, b;
    for (auto& row : b.odds) for (auto& v : row) v *= 3;
    for (const auto& z : kZones) CHECK(Decide(z, 5, a).band == Decide(z, 5, b).band);
    for (auto& row : b.odds) for (auto& v : row) v = 0;
    CHECK(Decide(Find("CambridgePDZone"), 5, b).band == 0);

    return failed ? 1 : (std::puts("world tests passed"), 0);
}
