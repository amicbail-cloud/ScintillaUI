#include "SpotCore.h"
#include <cstdio>

#define CHECK(x) do { if (!(x)) { std::printf("failed line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

using namespace Scintilla::Spot;

struct Block { Vec low, high; };
static Cast World(std::vector<Block> blocks) {
    return [blocks](Vec from, Vec to) -> std::optional<double> {
        const Vec d = to - from;
        double best = 2;
        for (const auto& b : blocks) {
            double in = 0, out = 1;
            const double o[3]{from.x, from.y, from.z}, v[3]{d.x, d.y, d.z};
            const double lo[3]{b.low.x, b.low.y, b.low.z}, hi[3]{b.high.x, b.high.y, b.high.z};
            bool hit = true;
            for (int i = 0; i < 3; ++i) {
                if (std::abs(v[i]) < 1e-9) { if (o[i] < lo[i] || o[i] > hi[i]) hit = false; continue; }
                double a = (lo[i] - o[i]) / v[i], c = (hi[i] - o[i]) / v[i];
                if (a > c) std::swap(a, c);
                in = std::max(in, a);
                out = std::min(out, c);
            }
            if (hit && in <= out && in < best) best = in;
        }
        if (best > 1) return std::nullopt;
        return best * std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    };
}
static Sweep Look(const Cast& cast, Vec feet) {
    Sweep sweep;
    sweep.Begin(feet);
    while (!sweep.Done()) sweep.Step(cast, 5);
    return sweep;
}

int main() {
    int failures = 0;
    const Block floor{{-2000, -2000, -20}, {2000, 2000, 0}};
    // A wall across, 30 thick, with a doorway from x = 0 to 80.
    const Block west{{-300, 200, 0}, {0, 230, 300}}, east{{80, 200, 0}, {380, 230, 300}};
    {
        const auto found = Look(World({floor, west, east}), {-50, 40, 0});
        const Edge *left = nullptr, *right = nullptr;
        for (const auto& e : found.edges) {
            if (std::abs(e.foot.x) < 4 && std::abs(e.foot.y - 200) < 3) left = &e;
            if (std::abs(e.foot.x - 80) < 4 && std::abs(e.foot.y - 200) < 3) right = &e;
        }
        CHECK(left && right);
        if (left) {
            CHECK(left->along.x > 0.99 && left->out.y < -0.99 && std::abs(left->foot.z) < 0.5);
            CHECK(left->run == kMetre);
            CHECK(left->reveal >= 25 && left->reveal <= 45);
        }
        if (right) CHECK(right->along.x < -0.99 && right->run == kMetre);
    }
    {   // the same wall with a window instead of a doorway: nothing at it
        const Block sill{{0, 200, 0}, {80, 230, 60}};
        const auto found = Look(World({floor, west, east, sill}), {-50, 40, 0});
        for (const auto& e : found.edges) CHECK(!(std::abs(e.foot.y - 200) < 3 && e.foot.x > -5 && e.foot.x < 85));
    }
    {   // a counter: low and long
        const auto found = Look(World({floor, {{-90, 150, 0}, {90, 180, 70}}}), {0, 0, 0});
        CHECK(found.lows.size() >= 1);
        if (!found.lows.empty()) {
            const auto& low = found.lows.front();
            CHECK(std::abs(low.top - 70) < 2 && low.out.y < -0.99);
            CHECK(Length(low.to - low.from) >= 150 && Length(low.to - low.from) <= 182);
            CHECK(std::abs(low.from.y - 150) < 2 && std::abs(low.from.z) < 0.5);
        }
    }
    {   // too tall to crouch behind, too short along, too low: no blue line
        CHECK(Look(World({floor, {{-90, 150, 0}, {90, 180, 130}}}), {0, 0, 0}).lows.empty());
        CHECK(Look(World({floor, {{-35, 150, 0}, {35, 180, 70}}}), {0, 0, 0}).lows.empty());
        CHECK(Look(World({floor, {{-90, 150, 0}, {90, 180, 20}}}), {0, 0, 0}).lows.empty());
    }
    {   // boxes stand on the floor against the face and stay within the line
        const auto box = Box({0, 0, 0}, {1, 0, 0}, {0, -1, 0}, kBodyDeep, kBodyTall);
        CHECK(box[0].z == 0 && box[4].z == kBodyTall && box[0].x == -kBodyWide / 2 && box[2].y == -(2 + kBodyDeep));
        CHECK(Along({0, 0, 0}, {100, 0, 0}, 0).x == 20 && Along({0, 0, 0}, {100, 0, 0}, 1).x == 80);
        CHECK(Along({0, 0, 0}, {100, 0, 0}, 0.5).x == 50 && Along({0, 0, 0}, {30, 0, 0}, 1).x == 15);
    }
    std::printf(failures ? "%d failed\n" : "spot tests passed\n", failures);
    return failures != 0;
}
