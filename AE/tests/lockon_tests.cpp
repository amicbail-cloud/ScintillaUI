#include <cstdlib>
#include "LockOnCore.h"
#include <cstdio>
#include <vector>

using namespace Scintilla::LockOn;

int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

static void SnapTests() {
    using namespace Scintilla::LockOn;
    auto expect = [](bool ok) { if (!ok) std::abort(); };
    expect(SnapSeconds(1) == 1.5 && SnapSeconds(5) == 1.0 && SnapSeconds(9) == 0.5 && SnapSeconds(15) == 0.5);
    Notice n;
    const std::uint32_t seven[]{7}, both[]{7, 8};
    n.Look(seven, 5);
    expect(!n.Ready(7, 1.0));  // only just appeared
    n.Look(seven, 0.6);
    expect(!n.Ready(7, 1.0));
    n.Look(both, 0.6);
    expect(n.Ready(7, 1.0) && !n.Ready(8, 1.0));  // each is timed on its own
    n.Look({}, 2.0);
    expect(n.Ready(7, 1.0));   // briefly hidden, still noticed
    n.Look({}, 2.0);
    expect(!n.Ready(7, 1.0));
    expect(InFront({0, 0, 0}, {0, 10, 0}, 0) && !InFront({0, 0, 0}, {0, -10, 0}, 0));
    expect(InFront({0, 0, 0}, {10, 1, 0}, 0) && InFront({0, 0, 0}, {10, 0, 0}, std::numbers::pi / 2));
}

int main() {
    SnapTests();
    const double half = std::numbers::pi / 2;
    CHECK(std::abs(AnglesTo({}, {0, 10, 0}).yaw) < 1e-9);
    CHECK(std::abs(AnglesTo({}, {10, 0, 0}).yaw - half) < 1e-9);
    CHECK(AnglesTo({}, {0, 10, 5}).pitch < 0);  // above is up
    CHECK(std::abs(Wrap(2 * std::numbers::pi + 0.1) - 0.1) < 1e-9);

    const std::vector<Candidate> c{{1, {-0.3, 0}, 500}, {2, {0.05, 0}, 2000}, {3, {0.3, 0}, 500}, {4, {2.0, 0}, 100}};
    CHECK(PickInitial(c, {}, 0.45, 3500) == 2u);
    CHECK(!PickInitial(c, {-2.0, 0}, 0.45, 3500));
    CHECK(PickInitial(c, {}, 0.45, 1000) != 2u);
    CHECK(PickSwitch(c, 2, +1) == 3u);
    CHECK(PickSwitch(c, 2, -1) == 1u);
    CHECK(PickSwitch(c, 3, +1) == 4u);
    CHECK(!PickSwitch(c, 1, -1));
    CHECK(!PickSwitch(c, 99, 1));

    // Across the north wrap, the target just past it is still "to the right".
    const std::vector<Candidate> north{{1, {3.1, 0}, 1}, {2, {-3.1, 0}, 1}};
    CHECK(PickSwitch(north, 1, +1) == 2u);

    Flick flick;
    CHECK(flick.Feed(0.01, 0.016) == 0);
    CHECK(flick.Feed(0.1, 0.016) == 1);
    CHECK(flick.Feed(0.2, 0.016) == 0);   // cooling down
    flick.Reset();
    CHECK(flick.Feed(-0.1, 0.016) == -1);
    flick.Reset();
    int slow = 0;
    for (int i = 0; i < 200; ++i) slow += std::abs(flick.Feed(0.002, 0.016));
    CHECK(slow == 0);                     // slow drift never switches

    StickFlick stick;
    CHECK(stick.Feed(0.5, 0.016) == 0);    // not pushed far enough
    CHECK(stick.Feed(0.9, 0.016) == 1);    // switches at once
    CHECK(stick.Feed(0.9, 0.016) == 0);    // once per push
    CHECK(stick.Feed(0.9, 0.5) == 1);      // then repeats while held
    CHECK(stick.Feed(0.0, 0.016) == 0);
    CHECK(stick.Feed(-0.9, 0.016) == -1);  // letting go re-arms it

    CHECK(Ease(12, 0) == 0);
    CHECK(std::abs((1 - Ease(12, 0.01)) * (1 - Ease(12, 0.01)) - (1 - Ease(12, 0.02))) < 1e-9);

    {
        CHECK(Step(Zone::Torso, Push::Up) == Zone::Head);
        CHECK(Step(Zone::Head, Push::Down) == Zone::Torso);
        CHECK(Step(Zone::Torso, Push::Down) == Zone::Legs);
        CHECK(Step(Zone::Legs, Push::Up) == Zone::Torso);
        CHECK(Step(Zone::Torso, Push::Left) == Zone::LeftArm);
        CHECK(Step(Zone::LeftArm, Push::Right) == Zone::Torso);
        CHECK(Step(Zone::Head, Push::Right) == Zone::RightArm);
        PartFlick f;
        CHECK(f.Feed(0.1, 0.9) == Push::Up);
        CHECK(f.Feed(0.1, 0.9) == Push::None);
        CHECK(f.Feed(0, 0) == Push::None);
        CHECK(f.Feed(-0.9, 0.2) == Push::Left);
    }
    {
        Shoulder s;
        CHECK(s.Offset(0.0F) == 0.0F);                 // the game's own side is left alone
        s.Toggle(24.0, true);
        CHECK(s.Offset(0.0F) == -48.0F);               // moved across by twice the distance
        CHECK(s.Offset(-48.0F) == -48.0F);             // its own value is not taken for the game's
        CHECK(s.Offset(5.0F) == -43.0F);               // a new one from the game is
        s.Toggle(-24.0, true);                         // measured while swapped: not believed
        CHECK(s.Side() == 24.0);
        CHECK(s.Offset(-43.0F) == 5.0F);               // back to the game's own
        s.Toggle(2.0, true);                           // a centred camera still goes somewhere
        CHECK(s.Side() == Shoulder::kAssumed);
        Shoulder wall;
        wall.Toggle(500.0, true);
        CHECK(wall.Side() == Shoulder::kFarthest);
        s.Toggle(0, true);
        s.Toggle(70.0, false);                         // still moving: keeps what it had
        CHECK(s.Side() == Shoulder::kAssumed);
    }
    {
        using enum PadButton;
        const Binds usual = ResolveBinds(0, 0, 1);
        CHECK(usual.lock == Aim && usual.hold == LeftBumper && usual.swap == LeftStick);
        const Binds taken = ResolveBinds(1, 0, 1);      // lock on the bumper: holding moves off it
        CHECK(taken.lock == LeftBumper && taken.hold != LeftBumper && taken.swap != taken.hold && taken.swap != LeftBumper);
        const Binds same = ResolveBinds(0, 1, 1);       // hold on the left stick click: swap moves
        CHECK(same.hold == LeftStick && same.swap != LeftStick);
        CHECK(Mask(Aim) == 0 && Mask(LeftBumper) == 0x0100 && Mask(Up) == 1);
        for (int l = 0; l < 8; ++l)
            for (int h = 0; h < 7; ++h)
                for (int s = 0; s < 7; ++s) {
                    const Binds b = ResolveBinds(l, h, s);
                    CHECK(b.lock != b.hold && b.lock != b.swap && b.hold != b.swap);
                }
    }
    std::printf(failures ? "%d failed\n" : "lock-on tests passed\n", failures);
    return failures ? 1 : 0;
}
