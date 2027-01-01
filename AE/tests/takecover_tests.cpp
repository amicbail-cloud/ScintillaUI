#include "TakeCoverCore.h"
#include <iostream>
#include <string>

using namespace Scintilla::TakeCover;

static int failed = 0, passed = 0;
static void Check(bool ok, const char* what) {
    if (ok) ++passed;
    else { ++failed; std::cout << "FAILED: " << what << "\n"; }
}

// A slab: its near face at y = face, from x = left to right, up to `top`.
struct Slab {
    double face, left, right, top;
    std::optional<double> operator()(double x, double y, double z, double dx, double dy, double reach) const {
        if (std::abs(dy) < 1e-9 || z > top) return std::nullopt;
        const double t = (face - y) / dy;
        if (t < 0 || t > reach) return std::nullopt;
        const double at = x + dx * t;
        if (at < left || at > right) return std::nullopt;
        return t;
    }
};

int main() {
    // Facing north at a tall wall 40 ahead that goes on both ways.
    const auto wall = Find(0, 0, 0, 0, Slab{40, -500, 500, 300});
    Check(wall && wall->tall, "a tall wall is found");
    Check(wall && std::abs(wall->away - 40) < 0.5 && std::abs(wall->ny + 1) < 1e-6, "its face and how far");
    Check(wall && wall->openRight < 0 && wall->openLeft < 0, "no end either way");
    Check(wall && std::abs(wall->RightX() - 1) < 1e-6, "facing it, right is east");
    Check(wall && std::abs(Facing(*wall, 0, 1.0)) < 1e-6, "towards the wall is north");
    Check(wall && std::abs(std::abs(Facing(*wall, 1, 1.0)) - std::numbers::pi) < 1e-6, "back to it is south");
    Check(wall && Facing(*wall, 2, 1.0) == 1.0, "or left as they stood");

    const auto corner = Find(0, 0, 0, 0, Slab{40, -500, 45, 300});
    Check(corner && corner->openRight > 40 && corner->openRight <= 55 && corner->openLeft < 0, "an end on the right");
    Check(corner && Side(*corner, -1.5) == 1, "the open end is taken whichever way the camera looks");
    const auto other = Find(0, 0, 0, 0, Slab{40, -30, 500, 300});
    Check(other && Side(*other, 1.5) == -1, "an end on the left");
    Check(wall && Side(*wall, 1.0) == 1 && Side(*wall, -1.0) == -1, "with no end, the way the camera looks");

    const auto low = Find(0, 0, 0, 0, Slab{40, -500, 500, 70});
    Check(low && !low->tall, "low cover is low");
    Check(!Find(0, 0, 0, 0, Slab{40, -500, 500, 30}), "a kerb is not cover");
    Check(!Find(0, 0, 0, 0, Slab{120, -500, 500, 300}), "a wall out of reach is left");
    Check(!Find(0, 0, 0, 0, Slab{40, -6, 6, 300}), "a post is not cover");
    const auto behind = Find(0, 0, 0, std::numbers::pi, Slab{40, -500, 500, 300});
    Check(behind && std::abs(behind->ny + 1) < 1e-6, "a wall behind them counts too");

    Check(std::string(EnterEvent(true, 1)) == "enterCoverStandingRight", "tall right");
    Check(std::string(EnterEvent(false, -1)) == "enterCoverLeft", "low left");

    Machine m;
    Check(m.Step(0.02, {}) == Do::Nothing && m.Now() == State::Out, "nothing until crouch is pressed by cover");
    Check(m.Step(0.02, {.start = true}) == Do::SwitchAway, "first the animation set is swapped");
    Check(m.Step(0.02, {.switched = true}) == Do::Nothing, "then a moment to settle");
    Do did = Do::Nothing;
    for (int i = 0; i < 20 && did == Do::Nothing; ++i) did = m.Step(0.02, {.switched = true});
    Check(did == Do::Enter && m.Now() == State::Entering, "then into cover");
    Check(m.Step(0.02, {.switched = true, .taken = true}) == Do::Nothing && m.Now() == State::In, "and stays");
    Check(m.Step(0.02, {.leave = true}) == Do::Exit, "leaving plays the way out");
    did = Do::Nothing;
    for (int i = 0; i < 40 && did == Do::Nothing; ++i) did = m.Step(0.02, {});
    Check(did == Do::SwitchBack && m.Now() == State::Out, "then their own set comes back");

    m.Reset();
    m.Step(0.02, {.start = true});
    int sent = 0;
    did = Do::Nothing;
    for (int i = 0; i < 300 && did != Do::SwitchBack; ++i) {
        did = m.Step(0.02, {});
        if (did == Do::Enter) ++sent;
    }
    Check(sent == kTries && did == Do::SwitchBack && m.Now() == State::Out, "refused, it gives up and swaps back");

    m.Reset();
    m.Step(0.02, {.start = true});
    Check(m.Step(0.02, {.drop = true}) == Do::SwitchBack && m.Now() == State::Out, "a menu or a load drops it at once");

    std::cout << passed << " passed, " << failed << " failed\n";
    return failed ? 1 : 0;
}
