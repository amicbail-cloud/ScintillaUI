#include "MoveCore.h"
#include <cstdio>
#include <utility>

using namespace Scintilla::Movement;
static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("failed line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

int main() {
    constexpr double dt = 1.0 / 60;
    CHECK(TurnStep(3.0, dt, {}) > TurnStep(1.0, dt, {}));                    // bigger turns go faster
    CHECK(TurnStep(1.0, dt, {true, false}) > TurnStep(1.0, dt, {}));         // sprinting turns quicker
    CHECK(TurnStep(1.0, dt, {false, true}) < TurnStep(1.0, dt, {}) / 4);     // little steering in the air
    CHECK(TurnStep(0.001, dt, {}) == 0.001 && TurnStep(-0.001, dt, {}) == -0.001);  // never overshoots
    CHECK(TurnStep(-2.0, dt, {}) == -TurnStep(2.0, dt, {}));
    CHECK(TurnStep(2.0, 0.0, {}) == 0);
    {
        double left = kPi - 0.01, t = 0;                                     // turning right round
        while (std::abs(left) > 0.05 && t < 2) { left -= TurnStep(left, dt, {}); t += dt; }
        CHECK(t > 0.12 && t < 0.6);
    }
    CHECK(Drive(1.0, 3.0, false) == 0.01 && Drive(1.0, 1.0, false) == 1.0 && Drive(1.0, 3.0, true) == 1.0);
    CHECK(Drive(1.4, 0.0, false) == 1.0);
    // Easing into a sharp turn: nothing for a gentle one, less and less up to a right angle, as before past it.
    CHECK(Drive(1.0, 0.4, false, true) == 1.0 && Drive(1.0, 1.0, false, true) < 1.0);
    CHECK(Drive(1.0, 1.4, false, true) < Drive(1.0, 1.0, false, true));
    CHECK(std::abs(Drive(1.0, kPi / 2, false, true) - kEaseTo) < 1e-9 && Drive(1.0, -1.0, false, true) == Drive(1.0, 1.0, false, true));
    CHECK(Drive(1.0, 3.0, false, true) == 0.01 && Drive(1.0, 1.4, true, true) == 1.0);
    // What they carry: nothing when light, and a full pack sets off, stops and turns slower.
    CHECK(Heft(0, 200) == 0 && Heft(60, 200) == 0 && Heft(200, 200) == 1 && Heft(500, 200) == 1 && Heft(5, 0) == 0);
    CHECK(Heft(130, 200) > 0.4 && Heft(130, 200) < 0.6);
    {
        const Feel light = Loaded(FeelFor(1), 0), full = Loaded(FeelFor(1), 1), own = Loaded(FeelFor(0), 1);
        CHECK(light.start == FeelFor(1).start && light.turn == FeelFor(1).turn);
        CHECK(full.start > light.start && full.stop > light.stop && full.turn < light.turn && full.lean == light.lean);
        CHECK(own.start > 0 && own.stop > 0 && own.turn < 1);
    }
    CHECK(HeldTurn(0.2, 0.1) == 0.1 && HeldTurn(-0.2, -0.1) == -0.1);   // held back
    CHECK(HeldTurn(0.05, 0.1) == 0.05 && HeldTurn(0.2, -0.1) == 0.2 && HeldTurn(0, 0.1) == 0);  // never quicker or reversed
    {
        Bounce b;
        CHECK(b.Filter({0, 1}, dt).y == 1);
        CHECK(Length(b.Filter({0, -0.2}, dt)) == 0);                         // spring-back ignored
        CHECK(b.Filter({0, -0.9}, dt).y == -0.9);                            // a real reversal is not
        for (int i = 0; i < 30; ++i) b.Filter({0, 0}, dt);
        CHECK(b.Filter({0, 0.2}, dt).y == 0.2);                              // a gentle walk later is fine
    }
    Situation s{true, true, true, true};
    CHECK(Decide(s) == Mode::Free);
    s.aiming = true; CHECK(Decide(s) == Mode::Strafe);
    s.aiming = false; s.locked = true; CHECK(Decide(s) == Mode::Strafe);
    s.locked = false; s.attacking = true; CHECK(Decide(s) == Mode::Strafe);
    s.able = false; CHECK(Decide(s) == Mode::Off);
    s.able = true; s.weaponOut = false; CHECK(Decide(s) == Mode::Off);
    AttackHold hold;
    CHECK(!hold.Step(false, dt) && hold.Step(true, dt) && hold.Step(false, 1.0) && !hold.Step(false, 1.0));
    {
        Follow follow;
        CHECK(follow.Step(1.0, true, false, 0.5) == 0);        // not straight away
        CHECK(follow.Step(1.0, true, false, 0.4) == 0);
        const double turn = follow.Step(1.0, true, false, 0.4);
        CHECK(turn > 0 && turn < 1.0);
        CHECK(follow.Step(-1.0, true, false, 0.1) < 0);
        CHECK(follow.Step(3.0, true, false, 0.1) == 0);        // running at the camera
        CHECK(follow.Step(1.0, true, true, 0.1) == 0);         // the player is looking about
        CHECK(follow.Step(1.0, true, false, 0.5) == 0);        // and it waits again
        CHECK(follow.Step(1.0, false, false, 5.0) == 0);       // standing still
    }
    {
        const Feel own = FeelFor(0), natural = FeelFor(1), quick = FeelFor(2), heavy = FeelFor(3);
        CHECK(FeelFor(-3).start == 0 && FeelFor(9).start == heavy.start);
        CHECK(quick.turn > natural.turn && natural.turn > heavy.turn && heavy.lean > natural.lean);
        Pace pace;
        CHECK(Length(pace.Step({0, 1}, own, dt)) == 1 && Length(pace.Step({0, 0}, own, dt)) == 0);  // as the game does
        const auto reach = [&](const Feel& feel) {
            Pace p;
            double t = 0;
            while (Length(p.Step({0, 1}, feel, dt)) < 1 && t < 3) t += dt;
            double s = 0;
            while (Length(p.Step({0, 0}, feel, dt)) > 0 && s < 3) s += dt;
            return std::pair{t, s};
        };
        CHECK(reach(quick).first < reach(natural).first && reach(natural).first < reach(heavy).first);
        CHECK(reach(quick).second < reach(natural).second && reach(natural).second < reach(heavy).second);
        CHECK(reach(heavy).first < 1.0 && reach(heavy).second < 0.45);
        pace.Reset();
        const double first = Length(pace.Step({0, 1}, natural, dt));
        CHECK(first >= kSetOff && first < 0.5);                             // sets off at a walk
        for (int i = 0; i < 60; ++i) pace.Step({0, 1}, natural, dt);
        CHECK(!pace.Braking() && pace.Step({0, 0}, natural, dt).y > 0.8 && pace.Braking());  // carries on
        for (int i = 0; i < 60; ++i) pace.Step({0, 1}, natural, dt);
        CHECK(pace.Step({0, -1}, natural, dt).y > -0.5);                    // drops to a walk to turn about
        CHECK(Length(pace.Step({0, 0.2}, natural, dt)) <= 0.2 + 1e-9);      // never more than is pushed
        const double held = Length(pace.Step({0, 1}, natural, 0.0));
        CHECK(Length(pace.Step({0, 1}, natural, 0.0)) == held);             // asked twice in a frame, no faster
    }
    std::printf(failures ? "%d failed\n" : "movement tests passed\n", failures);
    return failures != 0;
}
