#include "HeadCore.h"
#include <cstdio>

#define CHECK(x) do { if (!(x)) { std::printf("failed line %d: %s\n", __LINE__, #x); return 1; } } while (0)

using namespace Scintilla::Head;

int main() {
    Glance g;
    const Sight caps{1, Kind::Caps, 100, 0.2}, body{2, Kind::Body, 300, 0.2}, gun{3, Kind::Weapon, 50, 0.1};
    const Sight behind{4, Kind::Body, 100, 2.5}, far{5, Kind::Body, 900, 0.0};
    CHECK(g.Step({}, 0.2) == 0);
    const Sight out[]{behind, far};
    CHECK(g.Step(out, 0.2) == 0);
    const Sight one[]{caps};
    CHECK(g.Step(one, 0.2) == 1);
    const Sight all[]{caps, gun, body};
    CHECK(g.Step(all, 0.2) == 2);                  // a body before a gun before caps, however near
    const Sight nearer[]{body, {6, Kind::Body, 80, 0.3}};
    CHECK(g.Step(nearer, 0.2) == 2);               // no flicking between two of a kind
    for (int i = 0; i < 25; ++i) g.Step(all, 0.2);
    CHECK(g.Step(all, 0.2) != 2);                  // loses interest
    for (int i = 0; i < 400; ++i) g.Step({}, 0.2);
    CHECK(g.Step(all, 0.2) == 2);                  // and later looks again
    std::printf("head tests passed\n");
    return 0;
}
