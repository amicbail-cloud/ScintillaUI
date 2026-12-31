#include "BodyCore.h"
#include <cstdio>

#define CHECK(x) do { if (!(x)) { std::printf("failed line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

using namespace Scintilla::Body;

// A figure facing north, feet at nothing, right hand to the east.
static std::array<Capsule, kParts> Figure(const Sizes& sizes) {
    const Vec facing{0, 1, 0};
    const auto part = [&](int i, Vec a, Vec b) { return Make(a, b, facing, sizes[i]); };
    return {part(kHead, {0, 0, 112}, {0, 0, 119}), part(kNeck, {0, 0, 104}, {0, 0, 112}),
        part(kChest, {0, 0, 88}, {0, 0, 104}), part(kBelly, {0, 0, 68}, {0, 0, 88}),
        part(kUpperArmLeft, {-14, 0, 102}, {-16, 0, 80}), part(kUpperArmRight, {14, 0, 102}, {16, 0, 80}),
        part(kThighLeft, {-6, 0, 68}, {-7, 0, 36}), part(kThighRight, {6, 0, 68}, {7, 0, 36})};
}

int main() {
    int failures = 0;
    const auto body = Figure(kBare);

    CHECK(body[kChest].right.x > 0.99);
    CHECK(Inside(body[kHead], {0, 0, 115}, 1).has_value());
    CHECK(!Inside(body[kHead], {0, 20, 115}, 1).has_value());
    const auto in = Inside(body[kChest], {0, 5, 96}, 1);
    CHECK(in.has_value() && in->way.y > 0.99 && std::abs(in->depth - 4.0) < 0.01);

    Room room;
    room.forward = {0, 1, 0};
    room.outward = {1, 0, 0};
    // A pistol held up in front of the face: hand just off the chest, barrel going up past the chin and nose.
    const std::vector<Bit> pistol{{{0, 0, 0}, 3.5}, {{0, 1, 6}, 2}, {{0, 1, 12}, 2}, {{0, 1, 17}, 2}};
    const Vec hand{3, 6, 100};
    CHECK(Deepest(pistol, hand, body, room) > 1);
    const auto out = Clear(pistol, hand, body, room);
    CHECK(out.left < 0.3);
    CHECK(out.move.y >= 0);                       // never back through the face
    CHECK(Length(out.move) < 14);
    // Nothing in the way, nothing moved.
    CHECK(Length(Clear(pistol, {30, 25, 100}, body, room).move) < 1e-9);

    // Dead behind the middle of the head, it still comes out, and not backwards.
    const auto behind = Clear({{{0, 0, 0}, 2}}, {0, -1, 115}, body, room);
    CHECK(behind.left < 0.3);
    CHECK(behind.move.y > 0 || std::abs(behind.move.x) > 3);

    // A wall to the right, the gun hand's side: it clears the body without going into the wall.
    Room walled = room;
    walled.wall = true;
    walled.into = {1, 0, 0};
    walled.origin = {0, 0, 0};
    walled.at = 17;
    const auto tight = Clear(pistol, {6, 4, 100}, body, walled);
    CHECK(tight.left < 0.3);
    for (const auto& bit : pistol) CHECK(6 + tight.move.x + bit.from.x + bit.r <= 17.3);
    // A hand past the wall is brought back to it.
    CHECK(std::abs(Clear({{{0, 0, 0}, 3}}, {30, 20, 100}, body, walled).move.x + 16) < 0.01);

    // Low cover: what is above it may go over, what is below may not.
    Room low = walled;
    low.top = 90;
    CHECK(std::abs(Clear({{{0, 0, 0}, 3}}, {30, 20, 100}, body, low).move.x) < 1e-9);
    CHECK(Clear({{{0, 0, 0}, 3}}, {30, 20, 60}, body, low).move.x < -10);

    // Gear adds to a part; loose things far out do not; nothing shrinks below bare.
    // A forearm and hand held across the front of the chest.
    Fitter fitter(body, {{{-14, 14, 96}, {10, 14, 96}}});
    const Vec chestBone{0, 0, 96}, headBone{0, 0, 115};
    for (int i = 0; i < 200; ++i) {
        const double a = i * 0.0314159265 * 2;
        fitter.Add({13.5 * std::sin(a), 12 * std::max(0.0, std::cos(a)) + 7 * std::min(0.0, std::cos(a)), 96}, chestBone);
        fitter.Add({3 * std::sin(a), 3 * std::cos(a), 115}, headBone);                 // inside
        fitter.Add({60 * std::sin(a), 60 * std::cos(a), 96}, chestBone);               // far off
        fitter.Add({-14 + i * 0.12, 17 + std::sin(a), 96}, {-14 + i * 0.12, 14, 96});  // the forearm: not the chest
    }
    const auto fitted = fitter.Fit();
    CHECK(fitted[kChest].front > 10.5 && fitted[kChest].front <= 12.01);
    CHECK(fitted[kChest].side > 12.5 && fitted[kChest].side <= kBare[kChest].side + kMostGearSide);
    CHECK(std::abs(fitted[kChest].back - kBare[kChest].back) < 0.1);
    CHECK(fitted[kHead].front == kBare[kHead].front);
    CHECK(fitted[kThighLeft].side == kBare[kThighLeft].side);
    const auto armoured = Figure(fitted);
    CHECK(Deepest({{{0, 0, 0}, 1}}, {0, 10, 96}, armoured, room) > 0);
    CHECK(Deepest({{{0, 0, 0}, 1}}, {0, 10, 96}, body, room) == 0);

    std::vector<Vec> line;
    for (int i = 0; i <= 400; ++i) line.push_back({0, i * 0.1, 0});
    const auto few = Spread(line, 9);
    CHECK(few.size() == 9);
    double far1 = 0, far2 = 40;
    for (const auto& p : few) far1 = std::max(far1, p.y), far2 = std::min(far2, p.y);
    CHECK(far1 > 39.9 && far2 < 0.1);
    CHECK(Spread({{1, 1, 1}, {1, 1, 1}, {1, 1, 1}}, 5).size() == 1);

    CHECK(Half(0x3C00) == 1.0f);
    CHECK(Half(0xC000) == -2.0f);
    CHECK(Half(0x0000) == 0.0f);
    CHECK(std::abs(Half(0x5640) - 100.0f) < 0.001f);

    if (failures) std::printf("%d failed\n", failures);
    else std::printf("body tests passed\n");
    return failures ? 1 : 0;
}
