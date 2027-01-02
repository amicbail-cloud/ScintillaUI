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

    const std::vector<Candidate> c{{1, {-0.3, 0}, 500, 0.3}, {2, {0.05, 0}, 2000, 0.05}, {3, {0.3, 0}, 500, 0.3},
        {4, {2.0, 0}, 100, kOffScreen}};
    CHECK(PickInitial(c, 0.45, 3500) == 2u);
    CHECK(!PickInitial(c, 0.04, 3500));                 // a small circle with nothing in it
    CHECK(PickInitial(c, 0.45, 1000) != 2u);
    CHECK(!PickInitial(std::vector<Candidate>{c[3]}, 1.0, 3500));  // off the screen is out even at full size

    CHECK(AreaOff(0.5, 0.5, 16.0 / 9) == 0.0 && std::abs(AreaOff(1, 1, 16.0 / 9) - 1.0) < 1e-9);
    CHECK(AreaOff(0.75, 0.5, 16.0 / 9) > AreaOff(0.5, 0.75, 16.0 / 9));  // wider than it is tall
    CHECK(AreaOff(1.1, 0.5, 16.0 / 9) == kOffScreen);
    CHECK(std::abs(AreaRadius(1.0, 16.0 / 9) - 0.5737) < 1e-3);

    {
        const double frame = 1.0 / 60;
        Wander flick;
        for (int i = 0; i < 6; ++i) flick.Feed(1, 0, 0, 0, frame);   // a tenth of a second: a flick
        CHECK(flick.Feed(0, 0, 0, 0, frame) == 0.0);
        Wander push;
        double off = 0;
        for (int i = 0; i < 60; ++i) off = push.Feed(1, 0, 0, 0, frame);
        CHECK(off > 0.9 && off < 1.2);                               // held over for a second
        for (int i = 0; i < 60; ++i) off = push.Feed(0, 0, 0, 0, frame);
        CHECK(off < 0.01);                                           // let go: back on the target
        Wander mouse;
        CHECK(std::abs(mouse.Feed(0, 0, 0.3, 0.4, frame) - 0.5) < 1e-9);
    }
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
        s.Step(0.1);
        CHECK(s.Shift(40.0) == 0.0);                       // the game's own side is left alone
        s.Toggle();
        for (int i = 0; i < 200; ++i) s.Step(0.016);
        CHECK(std::abs(s.Shift(40.0) + 80.0) < 0.01);      // the mirrored spot
        CHECK(std::abs(s.Shift(2.0) + 60.0) < 0.01);       // a centred camera still goes somewhere
        CHECK(std::abs(s.Shift(500.0) + 160.0) < 0.1);
        s.Toggle();
        for (int i = 0; i < 200; ++i) s.Step(0.016);
        CHECK(s.Shift(40.0) == 0.0);
    }
    {
        using enum PadButton;
        const Binds usual = ResolveBinds(0, 1, 6);
        CHECK(usual.lock == Aim && usual.lean == LeftBumper && usual.hold == LeftStick && usual.swap == Right);
        const Binds taken = ResolveBinds(1, 1, 6);      // lock on the bumper: leaning moves off it
        CHECK(taken.lock == LeftBumper && taken.lean != LeftBumper);
        const Binds old = ResolveBinds(0, 0, 1);        // the old saved choices: the bumper is the lean's now
        CHECK(old.lean == LeftBumper && old.hold == LeftStick && old.swap == Right);
        CHECK(Mask(Aim) == 0 && Mask(LeftBumper) == 0x0100 && Mask(Up) == 1);
        for (int l = 0; l < 8; ++l)
            for (int h = 0; h < 7; ++h)
                for (int s = 0; s < 7; ++s)
                    for (int n = 0; n < 7; ++n) {
                        const Binds b = ResolveBinds(l, h, s, n);
                        CHECK(b.lock != b.hold && b.lock != b.swap && b.hold != b.swap);
                        CHECK(b.lean != b.lock && b.lean != b.hold && b.lean != b.swap);
                    }
    }
    {
        const Point hips{0, 0, 68}, head{0, 2, 113};
        const Point chest = Chest(hips, head, 0);
        CHECK(std::abs(chest.z - 90.4) < 0.01 && chest.y > 0 && chest.y < 2);
        CHECK(Chest({0, 0, 40}, {60, 0, 55}, 0).z == 40);     // a dog's head is out in front: left alone
        CHECK(Chest({0, 0, 100}, {0, 0, 116}, 0).z == 100);   // already high enough
    }
    {
        const Point from{0, 0, 100}, at{0, 4000, 100};
        const Point still = Lead(at, 0, 0, from, 4000);
        CHECK(still.x == 0 && still.y == 4000 && still.z == 100);
        const Point across = Lead(at, 300, 0, from, 4000);   // about a second's flight
        CHECK(across.x > 295 && across.x < 305 && across.y == 4000);
        CHECK(Lead(at, 300, 0, from, 30000).x == 0 && Lead(at, 300, 0, from, 0).x == 0);
        CHECK(Lead({0, 40000, 100}, 300, 0, from, 1000).x == 450);  // no further ahead than a second and a half
        const Point away = Lead(at, 0, 800, from, 4000);     // running away takes longer to reach
        CHECK(away.y > 4900 && away.y < 5010);
    }
    {   // a target crossing steadily: chasing alone trails it, keeping up with it does not; the same on the move
        for (const bool keeping : {false, true})
            for (const bool strafing : {false, true}) {
                const double dt = 1.0 / 60, share = 1.0 - std::exp(-9.0 * dt), pace = 140;  // units a second
                KeepUp follow;
                double yaw = 0;
                Point target{0, 700, 100}, player{0, 0, 0};
                for (int i = 0; i < 240; ++i) {
                    if (strafing) player.x -= pace * dt;
                    else target.x += pace * dt;
                    // The camera sits behind and swings round with the aim.
                    const Point eye{player.x - 150 * std::sin(yaw), player.y - 150 * std::cos(yaw), 100};
                    const Angles want = AnglesTo(eye, target);
                    const Angles keep = follow.Step(1, eye, target, player, dt);
                    yaw += Wrap(want.yaw - yaw) * share + (keeping ? keep.yaw : 0.0);
                }
                const Point eye{player.x - 150 * std::sin(yaw), player.y - 150 * std::cos(yaw), 100};
                const double trail = std::abs(Wrap(AnglesTo(eye, target).yaw - yaw)) * 850;
                CHECK(keeping ? trail < 3 : trail > 8);
            }
        KeepUp follow;
        const Point eye{0, -150, 100}, player{};
        follow.Step(1, eye, {0, 700, 100}, player, 0.016);
        CHECK(follow.Step(1, eye, {900, 700, 100}, player, 0.016).yaw == 0);  // a jump is not a movement
        CHECK(follow.Step(2, eye, {0, 700, 100}, player, 0.016).yaw == 0);    // nor is another target
    }
    std::printf(failures ? "%d failed\n" : "lock-on tests passed\n", failures);
    return failures ? 1 : 0;
}
