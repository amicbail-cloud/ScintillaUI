#include "CoverCore.h"
#include <cstdio>

#define CHECK(x) do { if (!(x)) { std::printf("failed line %d: %s\n", __LINE__, #x); return 1; } } while (0)

using namespace Scintilla::Cover;

int main() {
    CHECK(Stick(0.1) == 0 && Stick(1.0) == 1 && Stick(-1.0) == -1);
    CHECK(Stick(0.5) > 0.3 && Stick(0.5) < 0.5);

    Anchor a;
    const auto run = [&](bool held, double x, double y, bool crouched) {
        for (int i = 0; i < 200; ++i) a.Step(held, x, y, crouched, 0.016);
    };
    run(false, 1, 1, true);
    CHECK(a.Amount() == 0 && !a.Up());                          // the button is what does it
    run(true, -1, 0, false);
    CHECK(a.Side() == -1 && a.Offset() < -47 && a.View() == 1);
    run(true, 0.5, 0, false);
    CHECK(a.Side() == 1 && a.Offset() > 14 && a.Offset() < 24);  // further the harder it is pushed
    run(true, 0, 1, false);
    CHECK(!a.Up());                                       // already standing
    run(true, 0, 0.4, true);
    CHECK(!a.Up());                                       // a little way up does nothing
    run(true, 0, 1, true);
    CHECK(a.Up());
    run(true, 0, 1, false);
    CHECK(a.Up());                                        // standing them does not end it
    run(true, 0, 0.4, false);
    CHECK(a.Up());                                        // nor does easing off a little
    run(true, 0, 0, false);
    CHECK(!a.Up());
    run(false, 0, 0, false);
    CHECK(a.Amount() == 0 && a.View() == 0);
    TapHold button;
    const auto step = [&](bool down, int frames) {
        TapHold::Press last;
        for (int i = 0; i < frames; ++i) last = button.Step(down, 0.016);
        return last;
    };
    CHECK(!step(false, 5).tapped);                       // nothing pressed, nothing tapped
    CHECK(!step(true, 5).holding);                       // too short to be a hold yet
    CHECK(step(false, 1).tapped);                        // let go quickly: a tap
    CHECK(!step(false, 1).tapped);                       // once only
    CHECK(step(true, 30).holding);
    const auto after = step(false, 1);
    CHECK(!after.tapped && !after.holding);              // a hold is never also a tap
    step(true, 5);
    button.Reset();
    CHECK(!step(false, 1).tapped);                       // a menu in between forgets the press
    CHECK(EdgeType(0x40000002u) == 2 && EdgeType(0x80000006u) == 6);

    std::printf("cover tests passed\n");
    return 0;
}
