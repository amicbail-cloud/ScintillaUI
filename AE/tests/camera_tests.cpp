#include "CameraCore.h"

#include <cassert>
#include <cstdio>

using namespace Scintilla::Camera;

int main() {
    // Nothing in the way: the camera is where it was asked for.
    Room room;
    double now = 0;
    const auto step = [&](std::optional<double> hit, double wanted) { now += 1.0 / 60; return room.Step(hit, wanted, now, 1.0 / 60); };
    assert(step(std::nullopt, 120) == 120);

    // Found one frame and not the next: it comes in once and stays, without shaking.
    for (int i = 0; i < 120; ++i) step(i % 2 ? std::optional<double>{} : std::optional<double>{69.0}, 120);
    double low = 1000, high = 0;
    for (int i = 0; i < 60; ++i) {
        const double at = step(i % 2 ? std::optional<double>{} : std::optional<double>{69.0}, 120);
        low = std::min(low, at);
        high = std::max(high, at);
    }
    assert(std::abs(low - 61) < 0.5 && high - low < 0.01);

    // Once it is gone the camera goes back out, slowly.
    const double first = step(std::nullopt, 120);
    assert(first < 63);
    for (int i = 0; i < 240; ++i) step(std::nullopt, 120);
    assert(*room.held > 119);

    // Never nearer than the least, and never past what was asked for.
    for (int i = 0; i < 120; ++i) step(2.0, 120);
    assert(std::abs(*room.held - Room::kLeast) < 0.5);
    for (int i = 0; i < 120; ++i) step(std::nullopt, 20);
    assert(*room.held <= 20.001);

    // Drawn in along the same line.
    const At in = Within({0, 0, 0}, {0, 100, 0}, 40);
    assert(in[1] == 40);
    assert(Within({0, 0, 0}, {0, 30, 0}, 40)[1] == 30);

    // Over the right shoulder, looking north: behind them, to the east and above.
    const At cam = FromHead({0, 0, 100}, {0, 1, 0}, {1, 0, 0}, 110, 1, 0, 2.0);
    assert(cam[0] == kOverShoulder && cam[1] == -110 && cam[2] == 100 + kAboveHead);
    // Leant to the left, over the left shoulder.
    assert(FromHead({0, 0, 100}, {0, 1, 0}, {1, 0, 0}, 110, -1, -20, 2.0)[0] == -kOverShoulder - 20);
    // Aiming narrows the picture, and the camera comes in behind them so the head stays inside it.
    for (const double wide : {0.4, 0.6, 1.0})
        for (const double side : {-1.0, 1.0}) {
            const At close = FromHead({0, 0, 100}, {0, 1, 0}, {1, 0, 0}, 120, side, side * 48, wide);
            assert(std::abs(close[0] / close[1]) <= kFill * wide + 1e-9);
        }

    // Seen too far to one side, the camera is moved that way a bit at a time, until they are in far enough.
    assert(After(0, 0.3, 0.7, 60) == 0 && After(0, 0.9, 0.7, 60) > 0 && After(0, -0.9, 0.7, 60) < 0);
    double carried = 0, seen = 0;
    for (int i = 0; i < 100; ++i) {
        seen = 0.95 - carried / (0.7 * 60);  // what moving that far does to where they are seen
        carried = After(carried, seen, 0.7, 60);
    }
    assert(std::abs(seen - kEdge) < 0.01);
    for (int i = 0; i < 100; ++i) carried = After(carried, 5.0, 0.7, 160);
    assert(carried == kMostAfter);

    std::puts("camera: all passed");
}
