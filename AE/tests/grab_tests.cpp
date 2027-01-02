#include "GrabCore.h"
#include <cstdio>

using namespace Scintilla::Grab;
namespace Pose = Scintilla::Pose;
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
    {   // once gripped a thing goes where the hand goes and turns as it turns
        const auto same = [](Vec a, Vec b) { return Pose::Length(a - b) < 1e-6; };
        const Pose::HandWays grip{{0, 1, 0}, {0, 0, 1}};
        const Anchor anchor{grip, {0, 6, 3}, Pose::Identity()};
        const auto still = HeldAt(anchor, {10, 20, 30}, grip);
        CHECK(same(still.middle, {10, 26, 33}));
        // The hand turns to point east and rolls over: the thing goes round with it and turns over too.
        const Pose::HandWays turned{{1, 0, 0}, {0, 0, -1}};
        const auto moved = HeldAt(anchor, {10, 20, 30}, turned);
        CHECK(same(moved.middle, {16, 20, 27}));
        CHECK(same(Pose::Apply(moved.turn, {0, 0, 1}), {0, 0, -1}));

        CHECK(same(Ahead({2, 0, 0}, {0, 0, 0}, 6), {4, 0, 0}));
        CHECK(same(Ahead({20, 0, 0}, {0, 0, 0}, 6), {26, 0, 0}));

        const Vec from{100, 0, 0}, body{0, 0, 80};
        CHECK(same(AttractAt(from, body, 0), from) && same(AttractAt(from, body, 1), body));
        CHECK(AttractAt(from, body, 0.5).x > 70);  // slow away, fast in
        CHECK(AttractTime(0) == 0.25 && AttractTime(100) < AttractTime(200) && AttractTime(2000) == 0.6);
    }
    {   // the way the reach brings the hand: on top of low things, round the side at chest height, from in front above
        const Vec shoulder{0, 0, 100}, ahead{0, 1, 0}, outward{1, 0, 0};  // a right hand
        const auto low = GripFor(shoulder, {0, 30, 20}, ahead, outward);
        CHECK(low.palm.z < -0.8 && low.fingers.y > 0.5);
        const auto level = GripFor(shoulder, {0, 45, 95}, ahead, outward);
        CHECK(level.palm.x < -0.9 && std::abs(level.palm.z) < 0.3);      // palm in to the body's middle
        const auto above = GripFor(shoulder, {0, 30, 140}, ahead, outward);
        CHECK(above.palm.y > 0.6 && above.fingers.z > 0.6);              // palm away, fingers up
        const auto left = GripFor(shoulder, {0, 45, 95}, ahead, outward * -1.0);
        CHECK(left.palm.x > 0.9);
        for (double z = -20; z <= 170; z += 2) {                         // never palm up, and no jumps
            const auto g = GripFor(shoulder, {0, 35, z}, ahead, outward), next = GripFor(shoulder, {0, 35, z + 2}, ahead, outward);
            CHECK(g.palm.z < 0.35 && std::abs(Pose::Dot(g.palm, g.fingers)) < 1e-6);
            CHECK(Pose::Dot(g.palm, next.palm) > 0.9);
        }
        const auto hip = Carried(low, 1.0, ahead, outward);
        CHECK(hip.palm.x < -0.99 && hip.fingers.y > 0.9);
        CHECK(Pose::Length(Carried(low, 0.0, ahead, outward).palm - low.palm) < 1e-6);
    }
    {   // a hand on a box: on top of a low one, on the near face of a tall one
        const Vec low{-30, -20, 0}, crate{30, 20, 35}, locker{30, 20, 160};
        const auto top = OnBox({0, -50, 85}, low, crate, 6);
        CHECK(top.normal.z == 1 && top.at.z == 35 && top.at.y == -14 && top.at.x == 0);
        const auto face = OnBox({0, -50, 85}, low, locker, 6);
        CHECK(face.normal.y == -1 && face.at.y == -20 && face.at.z == 85);
        const auto flank = OnBox({70, 0, 85}, low, locker, 6);
        CHECK(flank.normal.x == 1 && flank.at.x == 30);
        const auto thin = OnBox({0, -50, 85}, {-2, -2, 0}, {2, 2, 10}, 6);
        CHECK(thin.at.x == 0 && thin.at.y == 0 && thin.at.z == 10);
        CHECK(Laid({0, -50, 100}, top, {0, 1, 0}).palm.z == -1);
        const auto flat = Laid({0, -50, 100}, face, {0, 1, 0});
        CHECK(flat.palm.y == 1 && flat.fingers.z > 0.9);
    }
    {   // the hand on a container something was taken from: out, there a moment after the last thing, and back
        const double arrives = RestArrives(false), let = RestLet(0, false);
        CHECK(arrives == kReachTime && let == arrives + kLinger && RestArrives(true) == kCrouchTime + kReachTime);
        CHECK(Rest(0, false, let).arm == 0 && Rest(arrives, false, let).arm == 1 && !Rest(arrives, false, let).done);
        CHECK(RestLet(2.0, false) == 2.0 + kLinger);                        // taking more keeps the hand there
        CHECK(Rest(2.5, false, RestLet(2.0, false)).arm == 1);
        CHECK(Rest(let + kReturnTime + 1e-9, false, let).done && Rest(let + kReturnTime + 1e-9, false, let).arm == 0);
        CHECK(Rest(0.1, true, RestLet(0, true)).arm == 0);                  // crouching comes first
        for (const bool crouching : {false, true})                          // taken again on the way back
            for (double a = 0; a <= 1.0; a += 0.1)
                CHECK(std::abs(Rest(RestResume(a, crouching), crouching, 100).arm - a) < 1e-6);
    }
    {   // flat things are taken from above, at whatever height
        CHECK(LiesFlat(1.5, 2, 12) && !LiesFlat(12, 2, 12) && !LiesFlat(6, 30, 30) && !LiesFlat(3, 4, 4));
        const Vec shoulder{0, 0, 100}, ahead{0, 1, 0}, outward{1, 0, 0};
        CHECK(GripFor(shoulder, {0, 35, 95}, ahead, outward, true).palm.z < -0.8);
        CHECK(GripFor(shoulder, {0, 35, 95}, ahead, outward).palm.z > -0.3);
    }
    {   // a loot list waits until a hand could be laid on the thing
        CHECK(LootReach(kRestFlat, 30, 1.0, false) && !LootReach(kRestFlat + 1, 30, 1.0, false));
        CHECK(LootReach(kRestFlat + kRestSlack, 30, 1.0, true) && !LootReach(kRestFlat + kRestSlack + 1, 30, 1.0, true));
        CHECK(!LootReach(kRestFlat, 30, 0.6, false) && LootReach(kRestFlat * 0.6, 30, 0.6, false));
        CHECK(!LootReach(kRestFlat + 1, 30, 1.6, false));  // a longer reach carries it no further than the hand goes
        CHECK(!LootReach(10, 300, 1.0, false) && !LootReach(10, -200, 1.0, false));
    }
    std::printf(failures ? "%d failed\n" : "grab tests passed\n", failures);
    return failures != 0;
}
