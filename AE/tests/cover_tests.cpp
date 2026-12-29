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
    CHECK(a.Amount() == 0 && a.Rise() == 0);                    // the button is what does it
    run(true, -1, 0, false);
    CHECK(a.Side() == -1 && a.Offset() < -47 && a.View() == 1);
    run(true, 0.5, 0, false);
    CHECK(a.Side() == 1 && a.Offset() > 14 && a.Offset() < 24);  // further the harder it is pushed
    run(true, 0, 1, false);
    CHECK(a.Rise() == 0 && !a.Up());                      // already standing
    run(true, 0, 0.45, true);
    CHECK(a.Rise() > 0.2 && a.Rise() < 0.45);             // as far as the stick is pushed
    run(true, 0, 1, true);
    CHECK(a.Rise() > 0.99);
    run(true, 0, 1, false);
    CHECK(a.Up() && a.Rise() > 0.99);                     // standing them does not end it
    run(true, 0, 0.45, false);
    CHECK(a.Up() && a.Rise() < 0.45);                     // and the stick still sets how far
    a.Step(true, 0, 0, false, 0.016);
    CHECK(a.Up() && a.Rise() > 0);                        // eases down before crouching
    run(true, 0, 0, false);
    CHECK(!a.Up() && a.Rise() == 0);
    run(false, 0, 0, false);
    CHECK(a.Amount() == 0 && a.View() == 0);
    std::printf("cover tests passed\n");
    return 0;
}
