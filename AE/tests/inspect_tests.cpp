#include "InspectCore.h"
#include <cmath>
#include <cstdio>

using namespace Scintilla::Inspect;

namespace {
int passed = 0, failed = 0;
void Check(bool ok, const char* what) {
    if (ok) ++passed;
    else { ++failed; std::printf("FAIL: %s\n", what); }
}
}

int main() {
    {
        Gate gate;
        Check(!gate.Step(false, false, 0.02).keep, "with nothing offered the button is the game's");
        Check(gate.Step(false, true, 0.02).keep, "an item on offer keeps the button back before it is pressed");
        Check(gate.Step(true, true, 0.02).keep, "and while it is down");
        const auto let = gate.Step(false, true, 0.02);
        Check(let.tapped && !let.held, "a tap is handed to the game once let go");
    }
    {
        Gate gate;
        gate.Step(false, true, 0.02);
        int held = 0;
        Gate::Seen seen;
        for (int i = 0; i < 60; ++i) {
            seen = gate.Step(true, true, 0.02);
            held += seen.held;
        }
        Check(held == 1 && seen.keep && !seen.tapped, "held, it inspects once and the game never sees it");
        Check(!gate.Step(false, true, 0.02).tapped, "and letting go does not take the item");
        Check(gate.Step(false, true, 0.02).keep, "then it is kept back again");
    }
    {
        Gate gate;
        gate.Step(true, false, 0.02);
        Check(!gate.Step(true, true, 0.02).keep, "a button already down is left with the game");
        Check(!gate.Step(false, true, 0.02).tapped, "and is not pressed again when let go");
    }
    {
        Gate gate;
        gate.Step(false, true, 0.02);
        gate.Step(true, true, 0.02);
        Check(gate.Step(false, false, 0.02).tapped, "a tap still reaches the game if the item has gone");
        gate.Step(false, true, 0.02);
        gate.Step(true, true, 0.02);
        bool held = false;
        for (int i = 0; i < 60; ++i) held = held || gate.Step(true, false, 0.02).held;
        Check(!held, "and nothing is inspected if it went while held");
    }
    {
        Around around;
        around.Step(0.1, -0.1, 1.0);
        Check(around.round == 0 && around.rise == 0, "a resting stick leaves the camera where it is");
        around.Step(1.0, 1.0, 0.5);
        Check(around.round > 0 && around.rise > 0, "right and up take it round to the right and above");
        for (int i = 0; i < 100; ++i) around.Step(1.0, 1.0, 0.1);
        Check(around.round == kRoundMost && around.rise == kRiseMost, "and only so far");
        for (int i = 0; i < 100; ++i) around.Step(-1.0, -1.0, 0.1);
        Check(around.round == -kRoundMost && around.rise == -kSinkMost, "either way");
    }
    Check(Out(0.2, true, true).arm == 0, "crouching comes before the reach");
    Check(Out(HeldFrom(false, true), false, true).lift == 1, "held up at the end of the way out");
    Check(Out(0.3, false, true).lift == 0, "not lifted before it is gripped");
    Check(Out(kLift, true, false).lift == 1, "an item past the arm just comes to the hand");
    Check(!Back(0.1, true, true).done && Back(HeldFrom(true, true), true, true).done, "putting back ends");
    Check(Back(0, false, true).lift == 1, "putting back starts from being held");
    Check(Away(0).stow == 0 && Away(kStow).stow == 1 && Away(kStow + kAway).done, "keeping goes to the hip and ends");
    {
        Turned turned;
        turned.Step(0.1, -0.15, false, false, 0.1);
        Check(turned.spin == 0 && turned.tilt == 0, "a resting stick turns nothing");
        for (int i = 0; i < 100; ++i) turned.Step(1, 1, true, false, 0.05);
        Check(turned.tilt == kTiltMost && turned.zoom == kNearest && turned.spin > 1, "turned, tipped and drawn in, within limits");
    }
    // Held up, a thing hangs clear above the hand whichever way it is turned.
    {
        for (const double reach : {3.0, 10.0, 25.0})
            Check(4.0 + Float(reach, 4.0) >= reach + kClear - 1e-9, "its far end stays off the hand");
        Check(Float(500, 4) == kWidest + kClear - 4, "something huge does not float out of the picture");
        Check(Float(2, 30) == 0, "never pushed down into the hand");
    }
    std::printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
