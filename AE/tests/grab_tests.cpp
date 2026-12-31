#include "GrabCore.h"
#include <cstdio>

using namespace Scintilla::Grab;
static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("failed line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

int main() {
    CHECK(HeldKind({}) == Held::Nothing);
    CHECK(HeldKind({false, true, false, true, false}) == Held::Nothing);       // a rifle on the back
    CHECK(HeldKind({true, true, true, false, false}) == Held::OneHanded);      // pistol
    CHECK(HeldKind({true, true, true, true, false}) == Held::TwoHanded);       // pistol with a stock
    CHECK(HeldKind({true, true, false, false, false}) == Held::TwoHanded);     // any other gun
    CHECK(HeldKind({true, false, false, false, false}) == Held::OneHanded);    // fists, a knife
    CHECK(HeldKind({true, false, false, false, true}) == Held::TwoHanded);     // a sledgehammer

    CHECK(Choose(Held::Nothing, false, 30) == Hand::Right && Choose(Held::Nothing, false, -30) == Hand::Left);
    CHECK(Choose(Held::OneHanded, true, 30) == Hand::Left);
    CHECK(Choose(Held::TwoHanded, false, 30) == Hand::Left);
    CHECK(Choose(Held::TwoHanded, true, 30) == Hand::None);                    // no hands free

    CHECK(Reachable(60, 0, 0, 1) && !Reachable(90, 0, 0, 1) && Reachable(90, 0, 0, 1.5));
    CHECK(!Reachable(40, 200, 0, 1) && !Reachable(40, -60, 0, 1) && !Reachable(40, 60, 3.0, 1));

    CHECK(Timeline(0, true).phase == Phase::Crouch && Timeline(0, false).phase == Phase::Reach);
    {
        bool gripped = false, carried = false, returned = false;
        double last = 0, arm = 0;
        for (double t = 0; t < 2.0; t += 0.01) {
            const At at = Timeline(t, false);
            CHECK(at.arm >= 0 && at.arm <= 1 && at.travel >= last - 1e-9);
            CHECK(std::abs(at.arm - arm) < 0.08);                              // no jumps
            last = at.travel;
            arm = at.arm;
            gripped = gripped || at.phase == Phase::Grip;
            carried = carried || at.phase == Phase::Carry;
            returned = returned || at.phase == Phase::Return;
        }
        CHECK(gripped && carried && returned && Timeline(2.0, true).phase == Phase::Done);
    }

    const Vec pivot{0, 0, 75}, shoulder{0, 0, 105};
    CHECK(Bend(pivot, shoulder, {0, 30, 100}, 45) == 0);                       // already in reach
    const double low = Bend(pivot, shoulder, {0, 50, 20}, 45), lower = Bend(pivot, shoulder, {0, 60, 0}, 45);
    CHECK(low > 0.2 && lower >= low && lower <= kMostBend + 1e-9);
    CHECK(Bend(pivot, shoulder, {0, 500, 0}, 45) <= kMostBend + 1e-9);
    CHECK(Bend(pivot, shoulder, {0, -50, 20}, 45) > 0.2);                      // bends the way the thing lies

    CHECK(std::abs(Lean(100, 14, kChest) - std::asin(0.5)) < 1e-9);            // below the chest: over
    CHECK(Lean(30, 0, kChest) == kMostOver);                                   // on the floor, close: as far as it goes
    CHECK(Lean(60, 64, kChest) == 0 && Lean(60, 90, kChest) < 0);              // above the chest: back a little
    CHECK(Lean(10, 170, kChest) == -kMostBack);
    CHECK(Lean(30, 0, kCrouchedChest) <= kMostOver && Lean(80, 0, kCrouchedChest) < Lean(80, 0, kChest));
    CHECK(BackBend(0.4, 0) == 0.4 && BackBend(0.4, 0.9) == 0.9 && BackBend(-0.3, 0) == -0.3);
    std::printf(failures ? "%d failed\n" : "grab tests passed\n", failures);
    return failures != 0;
}
