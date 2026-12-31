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

    CHECK(Reachable(100, 60, 0, 1) && !Reachable(130, 60, 0, 1) && Reachable(130, 60, 0, 1.5));
    CHECK(Reachable(65, 0, 0, 1) && !Reachable(100, 0, 0, 1) && Reachable(100, 0, 0, 1.5));  // the floor is closer
    CHECK(PickReach(0, 1) == kPickFloor && PickReach(kFloor, 1) == kPickFlat && PickReach(60, 2) == 2 * kPickFlat);

    {   // half a can's height upright, its width on its side; either way round of storing the turn
        namespace P = Scintilla::Pose;
        const P::Vec half{3, 3, 6}, up{0, 0, 1};
        const auto close = [](double a, double b) { return std::abs(a - b) < 1e-6; };
        const P::Mat tipped = P::AboutAxis({1, 0, 0}, std::numbers::pi / 2);
        for (const bool transposed : {false, true}) {
            CHECK(close(P::Extent(P::Identity(), transposed, half, up), 6));
            CHECK(close(P::Extent(tipped, transposed, half, up), 3));
        }
        CHECK(close(P::Extent(P::AboutAxis(up, 1.0), false, half, up), 6));
    }
    CHECK(Pull(0, false) == 0 && Pull(kReachTime + kGripTime, false) == 1 && Pull(kReachTime, true) < Pull(kReachTime, false));
    CHECK(!Reachable(40, 200, 0, 1) && !Reachable(40, -60, 0, 1) && !Reachable(40, 60, 3.0, 1));

    CHECK(Timeline(0, true).phase == Phase::Crouch && Timeline(0, false).phase == Phase::Reach);
    {
        bool gripped = false, carried = false, returned = false;
        double last = 0, arm = 0;
        for (double t = 0; t < 3.0; t += 0.01) {
            const At at = Timeline(t, false);
            CHECK(at.arm >= 0 && at.arm <= 1 && at.travel >= last - 1e-9);
            CHECK(std::abs(at.arm - arm) < 0.04);                              // no jumps
            last = at.travel;
            arm = at.arm;
            gripped = gripped || at.phase == Phase::Grip;
            carried = carried || at.phase == Phase::Carry;
            returned = returned || at.phase == Phase::Return;
        }
        CHECK(gripped && carried && returned && Timeline(3.0, true).phase == Phase::Done);
    }

    const auto degrees = [](double height, bool crouched) { return BendFor(height, crouched) * 180 / std::numbers::pi; };
    const auto near = [](double a, double b) { return std::abs(a - b) < 1e-6; };
    CHECK(near(degrees(30, false), 40) && near(degrees(56, false), 25));       // knee, hip
    CHECK(near(degrees(103, false), 0) && near(degrees(200, false), 0));       // a shelf: upright
    CHECK(near(degrees(-10, true), 5) && near(degrees(4, true), 5));           // the floor, crouched
    CHECK(near(degrees(60, true), 0));
    for (double h = -40; h < 120; h += 1) {
        CHECK(std::abs(degrees(h + 1, false) - degrees(h, false)) < 1.5);       // no steps
        CHECK(degrees(h, false) >= degrees(h + 1, false) && degrees(h, false) <= 40);
        CHECK(degrees(h, true) <= 5);
    }
    std::printf(failures ? "%d failed\n" : "grab tests passed\n", failures);
    return failures != 0;
}
