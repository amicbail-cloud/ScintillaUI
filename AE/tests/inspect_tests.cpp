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
        Check(let.tapped && let.keep, "a tap inspects, and the game never saw it");
    }
    {
        Gate gate;
        gate.Step(false, true, 0.02);
        Gate::Seen seen;
        for (int i = 0; i < 30; ++i) seen = gate.Step(true, true, 0.02);
        Check(!seen.keep && !seen.tapped, "held, it is handed to the game");
        Check(!gate.Step(false, true, 0.02).tapped, "and letting go does not inspect");
        Check(gate.Step(false, true, 0.02).keep, "then it is kept back again");
    }
    {
        Gate gate;
        gate.Step(true, false, 0.02);
        Check(!gate.Step(true, true, 0.02).keep, "a button already down is left with the game");
        Check(!gate.Step(false, true, 0.02).tapped, "and does not inspect when let go");
    }
    {
        Gate gate;
        gate.Step(false, true, 0.02);
        gate.Step(true, true, 0.02);
        Check(!gate.Step(false, false, 0.02).tapped, "an item gone before the tap ends is not inspected");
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
    std::printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
