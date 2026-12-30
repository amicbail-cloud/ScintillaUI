#include "CoverCore.h"
#include <cstdio>
#include <vector>

#define CHECK(x) do { if (!(x)) { std::printf("failed line %d: %s\n", __LINE__, #x); return 1; } } while (0)

using namespace Scintilla::Cover;

// Straight walls on a flat floor, each with a height, and rays against them.
struct Line { double ax, ay, bx, by, top; };
struct Room {
    std::vector<Line> lines;
    std::optional<double> operator()(double x, double y, double z, double dx, double dy, double reach) const {
        std::optional<double> best;
        for (const auto& l : lines) {
            if (z > l.top) continue;
            const double ex = l.bx - l.ax, ey = l.by - l.ay, den = dx * ey - dy * ex;
            if (std::abs(den) < 1e-9) continue;
            const double t = ((l.ax - x) * ey - (l.ay - y) * ex) / den, u = ((l.ax - x) * dy - (l.ay - y) * dx) / den;
            if (t >= 0 && t <= reach && u >= 0 && u <= 1 && (!best || t < *best)) best = t;
        }
        return best;
    }
};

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

    std::printf("cover tests passed\n");
        // A wall behind them that ends to their right (a corridor) and carries on to their left.
    const Room corridor{{{-300, 0, 40, 0, 300}, {40, 0, 40, -200, 300}}};
    const auto wall = FindWall(0, 30, 0, corridor);
    CHECK(wall && wall->tall && wall->ny > 0.99 && std::abs(wall->Away(0, 30) - 30) < 0.5);
    CHECK(wall->RightX() > 0.99);                                  // facing +y, their right is +x
    const auto edge = FindCorner(0, 30, 0, *wall, 1, corridor);
    CHECK(edge && *edge >= 40 && *edge <= 50);
    CHECK(!FindCorner(0, 30, 0, *wall, -1, corridor));             // only wall that way
    CHECK(StepOut(*edge) > *edge && StepOut(200) == kMostStep);

    CHECK(!FindWall(0, 90, 0, corridor));                          // too far off to take cover
    CHECK(!FindWall(0, 30, 0, Room{}));
    CHECK(!FindWall(0, 30, 0, Room{{{-4, 0, 4, 0, 300}}}));        // a post is not cover
    CHECK(!FindWall(0, 30, 0, Room{{{-200, 0, 200, 0, 20}}}));     // nor is a kerb

    const Room low{{{-200, 0, 200, 0, 70}}};
    const auto crate = FindWall(0, 40, 0, low);
    CHECK(crate && !crate->tall);

    // A side wall in the way means no corner that side, even if the wall behind stops.
    const Room boxed{{{-300, 0, 40, 0, 300}, {25, 0, 25, 200, 300}}};
    const auto inside = FindWall(0, 40, 0, boxed);
    CHECK(inside);
    CHECK(!FindCorner(0, 40, 0, *inside, inside->RightX() > 0.5 ? 1 : -1, boxed));

    CHECK(Meaning(*wall, 0, 1) == Push::Leave);                    // away from the wall
    CHECK(Meaning(*wall, 0, -1) == Push::None);                    // into it
    CHECK(Meaning(*wall, 1, 0) == Push::Right && Meaning(*wall, -1, 0) == Push::Left);
    return 0;
}
