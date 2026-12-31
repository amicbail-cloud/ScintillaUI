#include "StanceCore.h"
#include <cstdio>

#define CHECK(x) do { if (!(x)) { std::printf("failed line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main() {
    {
        using namespace Scintilla::Stance;
        // Sandbags stop part way up; a wall does not; nothing low down is not a top.
        CHECK(std::abs(TopOf([](double h) { return h < 55 ? std::optional<double>{25} : std::nullopt; }, 25) - 57) < 0.1);
        CHECK(TopOf([](double) { return std::optional<double>{25}; }, 25) == kNoTop);
        CHECK(TopOf([](double) { return std::optional<double>{}; }, 25) == kNoTop);
        CHECK(TopOf([](double h) { return std::optional<double>{h < 55 ? 25.0 : 70.0}; }, 25) < 60);
    }
    using namespace Scintilla::Stance;
    const auto wall = [](double d) { return std::optional<Wall>{Wall{d, 0}}; };
    const auto run = [](Lean& lean, double seconds, bool able, double speed, double stick, const Seen& seen) {
        for (double t = 0; t < seconds; t += 0.02) lean.Step(0.02, able, speed, stick, seen);
    };
    Seen beside;
    beside.left = wall(40);
    beside.right = wall(30);

    // Nothing until stood still a moment; then the nearer wall.
    Lean lean;
    run(lean, 0.4, true, 0, 0, beside);
    CHECK(lean.against == Against::Nothing && lean.amount == 0);
    run(lean, 1.5, true, 0, 0, beside);
    CHECK(lean.against == Against::Right && lean.amount > 0.95 && std::abs(lean.distance - 30) < 0.5);

    // Moving comes straight off it, and so does a push of the stick before there is any speed.
    run(lean, 0.3, true, 200, 1, beside);
    CHECK(lean.against == Against::Nothing && lean.amount == 0);
    run(lean, 2.0, true, 0, 0, beside);
    run(lean, 0.3, true, 0, 0.8, beside);
    CHECK(lean.against == Against::Nothing);
    run(lean, 2.0, true, 0, 0, beside);
    run(lean, 0.3, false, 0, 0, beside);  // aiming
    CHECK(lean.against == Against::Nothing);

    // A wall behind wins, unless the camera is on its side of them.
    Seen all = beside;
    all.back = wall(35);
    Lean back;
    run(back, 2.0, true, 0, 0, all);
    CHECK(back.against == Against::Back);
    all.cameraBehind = true;
    Lean shy;
    run(shy, 2.0, true, 0, 0, all);
    CHECK(shy.against == Against::Right);

    // Too far off is left alone; a wall that goes is let go after a moment.
    Seen far;
    far.left = wall(52);
    Lean none;
    run(none, 2.0, true, 0, 0, far);
    CHECK(none.against == Against::Nothing);
    Lean gone;
    run(gone, 2.0, true, 0, 0, beside);
    run(gone, 0.1, true, 0, 0, Seen{});
    CHECK(gone.against == Against::Right && gone.amount > 0.9);
    run(gone, 0.6, true, 0, 0, Seen{});
    CHECK(gone.against == Against::Nothing);

    // The body tips no further than looks right, and slides a little for the rest.
    CHECK(Meet(18, 14, 95).tilt == 0 && Meet(18, 14, 95).slide == 0);
    const auto near = Meet(30, 14, 95);
    CHECK(std::abs(near.tilt - std::asin(10.0 / 95)) < 1e-9 && near.slide < 1e-9);
    const auto wide = Meet(46, 5, 95);
    CHECK(wide.tilt == kMostTilt && wide.slide > 0 && wide.slide <= kMostSlide);
    std::printf("stance tests passed\n");
    return 0;
}
