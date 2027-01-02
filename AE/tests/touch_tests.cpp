#include "TouchCore.h"
#include <cstdio>

#define CHECK(x) do { if (!(x)) { std::printf("failed line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main() {
    using namespace Scintilla::Pose;
    const auto same = [](Vec a, Vec b) { return Length(a - b) < 1e-6; };

    // A flat wall beside: found, with its slant. A post, a wall too far off or one across the way: not.
    CHECK(FindWall(30, 30, 30) && FindWall(30, 30, 30)->distance == 30 && FindWall(30, 30, 30)->slant == 0);
    CHECK(FindWall(25, 36, 31)->slant == 0.5);
    CHECK(!FindWall(30, std::nullopt, 30) && !FindWall(30, 30, std::nullopt) && !FindWall(30, 30, 70));
    CHECK(!FindWall(10, 60, 35) && !FindWall(75, 75, 75));

    // The hand waits a moment, takes the nearer side, holds through a short gap, then comes away.
    Touch touch;
    const auto wall = [](double d) { return std::optional<Wall>{Wall{d, 0}}; };
    for (int i = 0; i < 10; ++i) touch.Step(0.02, true, wall(40), wall(30));
    CHECK(touch.side == 0 && touch.amount == 0);
    for (int i = 0; i < 100; ++i) touch.Step(0.02, true, wall(40), wall(30));
    CHECK(touch.side == 1 && touch.amount > 0.99 && touch.wall.distance == 30);
    for (int i = 0; i < 5; ++i) touch.Step(0.02, true, wall(20), std::nullopt);
    CHECK(touch.side == 1 && touch.amount > 0.95);  // a nearer wall the other side does not steal it
    for (int i = 0; i < 10; ++i) touch.Step(0.02, true, std::nullopt, std::nullopt);
    CHECK(touch.side == 1 && touch.amount < 0.9 && touch.amount > 0.3);
    for (int i = 0; i < 100; ++i) touch.Step(0.02, true, std::nullopt, std::nullopt);
    CHECK(touch.side == 0);
    // Drawing a weapon takes it away even with the wall still there.
    for (int i = 0; i < 100; ++i) touch.Step(0.02, true, wall(30), std::nullopt);
    CHECK(touch.side == -1 && touch.amount > 0.99);
    for (int i = 0; i < 100; ++i) touch.Step(0.02, false, wall(30), std::nullopt);
    CHECK(touch.side == 0 && touch.amount < 0.02);

    // The elbow bends until the wrist is as far from the shoulder as asked, then the whole arm points there.
    const Vec shoulder{0, 0, 100}, forward{0, 1, 0};
    for (const Vec bend : {Vec{0, 0, 0}, Vec{0, 6, 2}}) {  // straight, and already a little bent
        const Vec elbow = shoulder + Vec{0, 0, -22} + Vec{0, -bend.z, 0}, wrist = elbow + Vec{0, bend.y, -20};
        const Vec target{25, 10, 92};
        const auto first = BendElbow(shoulder, elbow, wrist, Length(target - shoulder), forward);
        const Vec bent = elbow + Apply(Matrix(first), wrist - elbow);
        CHECK(std::abs(Length(bent - shoulder) - Length(target - shoulder)) < 1e-6);
        if (bend.y == 0) CHECK(bent.y > elbow.y);  // folds with the wrist forwards
        const Mat second = Matrix(Point(bent - shoulder, target - shoulder));
        CHECK(same(shoulder + Apply(second, bent - shoulder), target));
    }
    // Out of reach, it stops just short of straight.
    const auto far = BendElbow(shoulder, {0, 4, 78}, {0, 0, 58}, 500, forward);
    CHECK(std::abs(Length(Vec{0, 4, 78} + Apply(Matrix(far), Vec{0, -4, -20}) - shoulder) - kStretch * (std::hypot(4, 22) + std::hypot(4, 20))) < 1e-6);
    // The elbow goes out and down, further back for a low reach, and does not jump as the reach moves.
    {
        const Vec ahead{0, 1, 0}, out{1, 0, 0};
        const Vec level = ElbowPole(ahead, ahead, out), low = ElbowPole(Unit({0, 1, -2}), ahead, out);
        CHECK(level.z < -0.5 && level.x > 0.2 && low.y < -0.3);
        for (double z = -3; z <= 3; z += 0.05)
            for (const double x : {-1.0, 0.0, 1.0}) {
                const Vec reach = Unit({x, 1, z}), pole = ElbowPole(reach, ahead, out);
                CHECK(std::abs(Dot(pole, reach)) < 1e-6 && std::abs(Length(pole) - 1) < 1e-6);
                CHECK(Dot(pole, ElbowPole(Unit({x, 1, z + 0.05}), ahead, out)) > 0.95);
            }
    }
    // A turn near half a circle carries on the way it was going.
    CHECK(Unwrap(3.0, -3.1) > 3.0 && Unwrap(-3.0, 3.1) < -3.0 && std::abs(Unwrap(0.2, 0.3) - 0.3) < 1e-9);
    CHECK(std::abs(Unwrap(4.6, 4.8)) < std::numbers::pi);
    // A wrist goes only so far.
    {
        const HandWays along{{0, 1, 0}, {0, 0, -1}}, back{{0, 0, 1}, {0, 1, 0}};
        CHECK(same(BentNoFurther(along, {0, 1, 0}).fingers, along.fingers));
        const auto held = BentNoFurther(back, {0, 0, -1});
        CHECK(std::abs(std::acos(Dot(held.fingers, {0, 0, -1})) - kWristMost) < 1e-6);
        CHECK(std::abs(Dot(held.fingers, held.palm)) < 1e-6);
    }

    CHECK(Point({1, 0, 0}, {1, 0, 0}).angle == 0);
    CHECK(same(Apply(Matrix(Point({1, 0, 0}, {-1, 0, 0})), {1, 0, 0}), {-1, 0, 0}));

    // Part of a turn is the same turn, shorter, for any turn including a half one.
    for (const double angle : {0.3, 2.0, std::numbers::pi}) {
        const Vec about = Unit({1, 2, -1});
        const auto back = Axis(AboutAxis(about, angle));
        CHECK(std::abs(back.angle - angle) < 1e-6 && std::abs(std::abs(Dot(back.axis, about)) - 1) < 1e-6);
    }
    CHECK(Axis(Identity()).angle == 0);
    CHECK(std::abs(AngleAbout({0, 0, 1}, {1, 0, 5}, {0, 1, -2}) - std::numbers::pi / 2) < 1e-9);

    // The palm is on the thumb tip's side, for either hand, and the hand can be turned to face any way.
    for (const double hand : {1.0, -1.0}) {
        const HandWays now = Ways({0, 0, 0}, {hand, 0, -5}, {0, 0, -5}, {-hand * 2, 0, -5}, {hand, 2, -4});
        CHECK(same(now.fingers, {0, 0, -1}) && same(now.palm, {0, 1, 0}));
        const HandWays want{Unit({0, 0.4, 0.9}), {1, 0, 0}};
        const Mat turn = Between(now, want);
        CHECK(same(Apply(turn, now.fingers), want.fingers) && same(Apply(turn, now.palm), want.palm));
    }
    // Straight ahead: close and facing it, nearly square on. A little further is allowed once the hands are there.
    CHECK(FindWallAhead(30, 30, 30, false) && FindWallAhead(30, 30, 30, false)->slant == 0);
    CHECK(std::abs(FindWallAhead(23, 37, 30, false)->slant - 0.5) < 1e-9);
    CHECK(!FindWallAhead(10, 40, 25, false) && !FindWallAhead(30, std::nullopt, 30, false) && !FindWallAhead(30, 30, 60, false));
    CHECK(!FindWallAhead(42, 42, 42, false) && FindWallAhead(42, 42, 42, true) && !FindWallAhead(50, 50, 50, true));

    Press press;
    for (int i = 0; i < 10; ++i) press.Step(0.02, true, wall(30));
    CHECK(!press.on);
    for (int i = 0; i < 100; ++i) press.Step(0.02, true, wall(24));
    CHECK(press.on && press.amount > 0.99 && press.wall.distance == 24);
    for (int i = 0; i < 5; ++i) press.Step(0.02, true, std::nullopt);
    CHECK(press.on && press.amount > 0.95);
    for (int i = 0; i < 100; ++i) press.Step(0.02, true, std::nullopt);
    CHECK(!press.on);
    for (int i = 0; i < 100; ++i) press.Step(0.02, true, wall(24));
    for (int i = 0; i < 100; ++i) press.Step(0.02, false, wall(24));
    CHECK(!press.on && press.amount < 0.02);

    // Running at a wall the hands go up at once, and quickly.
    Press brace;
    brace.Step(0.02, true, wall(40), true);
    CHECK(brace.on && brace.amount > 0.2 && brace.hurry > 0);
    for (int i = 0; i < 9; ++i) brace.Step(0.02, true, wall(30), false);
    CHECK(brace.amount > 0.9);
    for (int i = 0; i < 60; ++i) brace.Step(0.02, true, wall(30), false);
    CHECK(brace.on && brace.hurry == 0);
    CHECK(RecentSpeed(350, 0, 0.1) == 260 && RecentSpeed(0, 300, 0.1) == 300);

    // A hand moving from the wall beside to the one ahead goes between the two spots.
    const HandAt beside{1.0, {30, 10, 95}, {1, 0, 0}}, infront{1.0, {14, 30, 95}, {0, 1, 0}};
    CHECK(Blend({}, {}).amount == 0);
    CHECK(Blend(beside, {}).amount == 1 && same(Blend(beside, {}).point, beside.point) && Blend(beside, {}).ahead == 0);
    CHECK(same(Blend({}, infront).point, infront.point) && same(Blend({}, infront).into, infront.into));
    const HandAt half = Blend(beside, infront);
    CHECK(half.amount == 1 && half.ahead == 0.5 && same(half.point, {22, 20, 95}));
    CHECK(std::abs(Length(half.into) - 1) < 1e-9);
    std::printf("wall touch: ok\n");
    return 0;
}
