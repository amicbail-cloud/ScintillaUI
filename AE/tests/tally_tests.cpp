// g++ -std=c++23 -Iinstinct/src tests/tally_tests.cpp
#include "TallyCore.h"
#include <cstdio>
#include <cstdlib>

using Scintilla::Tally::Hits;

#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

int main() {
    const double dt = 1.0 / 60;
    {   // a round, then the health drops
        Hits t;
        t.Watch(1, 100, false, dt);
        CHECK(t.Fired(1, 1, 0.5).empty());
        const auto r = t.Watch(1, 80, false, dt);
        CHECK(r.size() == 1 && r[0].hit && t.fired == 1 && t.hit == 1 && t.expected == 0.5);
    }
    {   // the drop shows a frame before the round is seen to leave
        Hits t;
        t.Watch(1, 100, false, dt);
        CHECK(t.Watch(1, 80, false, dt).empty());
        const auto r = t.Fired(1, 1, 0.4);
        CHECK(r.size() == 1 && r[0].hit);
    }
    {   // nothing happens: a miss once the flight time is up
        Hits t;
        t.Watch(1, 100, false, dt);
        t.Fired(1, 1, 0.3);
        int results = 0;
        for (int i = 0; i < 60; ++i) results += static_cast<int>(t.Watch(1, 100, false, dt).size());
        CHECK(results == 1 && t.fired == 1 && t.hit == 0);
    }
    {   // an old drop is not claimed by a later round
        Hits t;
        t.Watch(1, 100, false, dt);
        t.Watch(1, 80, false, dt);
        for (int i = 0; i < 30; ++i) t.Watch(1, 80, false, dt);
        CHECK(t.Fired(1, 1, 0.4).empty());
    }
    {   // the killing round counts, the one behind it does not count as a second hit
        Hits t;
        t.Watch(1, 10, false, dt);
        t.Fired(1, 2, 0.5);
        const auto r = t.Watch(1, 0, true, dt);
        CHECK(r.size() == 2 && r[0].hit && !r[1].hit && !t.Waiting());
    }
    {   // small damage over time is not a hit
        Hits t;
        t.Watch(1, 100, false, dt);
        t.Fired(1, 1, 0.5);
        CHECK(t.Watch(1, 99.6, false, dt).empty());
    }
    {   // a new target starts afresh, and its lower health is not a hit
        Hits t;
        t.Watch(1, 100, false, dt);
        t.Fired(1, 1, 0.5);
        CHECK(t.Watch(2, 20, false, dt).empty() && !t.Waiting() && t.fired == 0);
    }
    std::puts("tally tests passed");
}
