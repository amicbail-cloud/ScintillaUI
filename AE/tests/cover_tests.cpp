#include "CoverCore.h"
#include <cstdio>

#define CHECK(x) do { if (!(x)) { std::printf("failed line %d: %s\n", __LINE__, #x); return 1; } } while (0)

using namespace Scintilla::Cover;

// A wall 60 units north, from x = `left` to x = `right`.
struct Wall {
    double left, right;
    std::optional<double> operator()(const Point& a, const Point& b) const {
        const double dy = b.y - a.y;
        if (std::abs(dy) < 1e-9) return std::nullopt;
        const double t = (60 - a.y) / dy;
        const double x = a.x + (b.x - a.x) * t;
        return t >= 0 && t <= 1 && x >= left && x <= right ? std::optional<double>(t) : std::nullopt;
    }
};

// A wall 60 units north that bends away past x = 20, going back `slope` units for every unit sideways.
struct Bent {
    double slope;
    std::optional<double> operator()(const Point& a, const Point& b) const {
        for (int i = 1; i <= 2000; ++i) {
            const double t = i / 2000.0, x = a.x + (b.x - a.x) * t, y = a.y + (b.y - a.y) * t;
            if (y >= 60 + (x > 20 ? (x - 20) * slope : 0)) return t;
        }
        return std::nullopt;
    }
};
// The same wall with a narrow slot in it.
struct Slot {
    std::optional<double> operator()(const Point& a, const Point& b) const {
        if (auto t = Wall{-500, 500}(a, b)) {
            const double x = a.x + (b.x - a.x) * *t;
            return x > 16 && x < 30 ? std::nullopt : t;
        }
        return std::nullopt;
    }
};

int main() {
    const Point chest{0, 0, 100};
    auto right = Find(Wall{-500, 20}, chest, 0);
    CHECK(right && right->side == 1 && std::abs(right->edge - 20) < 2 && std::abs(right->wall - 60) < 1e-6);
    CHECK(right->lean > 17 && right->lean < 22);
    auto left = Find(Wall{-20, 500}, chest, 0);
    CHECK(left && left->side == -1 && left->lean > right->lean);  // the gun is on the right, so further to go
    CHECK(!Find(Wall{-500, 500}, chest, 0));  // the middle of a long wall
    CHECK(!Find(Wall{100, 200}, chest, 0));   // nothing ahead
    CHECK(!Find(Wall{-500, 20}, chest, 3.14159));  // facing away

    CHECK(!Find(Bent{1.0}, chest, 0));    // a 45 degree bend
    CHECK(!Find(Bent{4.0}, chest, 0));    // a sharper one
    CHECK(!Find(Slot{}, chest, 0));       // a crack

    Peek peek;
    for (int i = 0; i < 100; ++i) peek.Step(right, true, 0.016);
    CHECK(peek.Blend() > 0.99 && peek.Offset() > 17);
    for (int i = 0; i < 100; ++i) peek.Step(left, true, 0.016);
    CHECK(peek.Held() && peek.Side() == 1);  // another corner does not take over
    for (int i = 0; i < 100; ++i) peek.Step(std::nullopt, true, 0.016);
    CHECK(peek.Held() && peek.Blend() > 0.99);  // nor does losing sight of it
    for (int i = 0; i < 100; ++i) peek.Step(std::nullopt, false, 0.016);
    CHECK(!peek.Near() && peek.Offset() == 0);  // letting go of aim does
    for (int i = 0; i < 100; ++i) peek.Step(left, true, 0.016);
    CHECK(peek.Side() == -1);
    for (int i = 0; i < 100; ++i) peek.Step(std::nullopt, false, 0.016);
    for (int i = 0; i < 100; ++i) peek.Step(right, false, 0.016);
    CHECK(peek.Near() && peek.Blend() == 0);  // shown, not leaned
    std::printf("cover tests passed\n");
    return 0;
}
