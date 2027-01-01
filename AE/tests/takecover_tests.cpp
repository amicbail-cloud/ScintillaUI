#include "TakeCoverCore.h"
#include <array>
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
    Check(m.Step(0.02, {}) == Do::Nothing && m.Now() == State::Out, "nothing until the button is held by cover");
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

    const auto end = Find(0, 0, 0, 0, Slab{40, -500, 45, 300});
    Check(end && std::abs(end->endRight - 45) < 1.0 && end->endLeft < 0, "the end is found closely");
    const auto close = Find(0, 0, 0, 0, Slab{40, -500, 17, 300});
    Check(close && std::abs(close->endRight - 17) < 1.0, "and one nearer than the first look");

    const Wall flat = WallOf(*wall, 0, 0);
    Check(std::abs(flat.Out(0, 0) - 40) < 0.5 && std::abs(flat.Along(10, 0) - 10) < 0.5, "the wall as a line");
    const Spot up = Stand(flat, 3, 0);
    Check(std::abs(up.x - 3) < 0.5 && std::abs(up.y - (40 - kStand)) < 0.5, "brought up against it, straight in");
    const Spot kept = Stand(WallOf(*close, 0, 0), 0, 0);
    Check(std::abs(kept.x - (17 - kClear)) < 1.0, "and moved back from the corner");
    const Spot both = Stand(Wall{0, 40, 0, -1, 10, 20}, 0, 0);
    Check(std::abs(both.x + 5) < 1e-6, "on something narrow they stand in the middle");

    const Part body[]{{0, 20, 10}, {14, 24, 5}};
    const Spot in = Press(flat, body);
    Check(std::abs(in.y - (10 - kSkin)) < 0.5 && std::abs(in.x) < 0.5, "the body is drawn in until a part touches");
    const Spot through = Press(flat, std::array<Part, 1>{{{0, 35, 10}}});
    Check(through.y < -5 && through.y > -6, "or out again if the animation has it inside the wall");
    const Spot round = Press(Wall{0, 40, 0, -1, 15, -1}, body);
    Check(round.x < -5 && std::abs(round.x - (15 - kCorner - 19)) < 1e-6, "and along, off the corner");
    const Spot away = Press(flat, std::array<Part, 1>{{{0, -60, 5}}});
    Check(std::abs(away.y - kMostPress) < 1e-6, "never further than its limit");

    const double north = 0, east = std::numbers::pi / 2;  // which way the camera looks
    Check(Stick(*wall, north, 0, -1).away > 0.99, "facing the wall, down is away from it");
    Check(Stick(*wall, north, 1, 0).right > 0.99, "and right is their right");
    Check(Stick(*wall, east, 1, 0).away > 0.99, "with the wall on the left of the screen, right is away");
    Check(Stick(*wall, east, 0, 1).right > 0.99, "and up goes along it");

    Held held{0.35};
    int counted = 0;
    for (int i = 0; i < 40; ++i) counted += held.Step(0.02, true);
    Check(counted == 1, "a button held counts once");
    held.Step(0.02, false);
    for (int i = 0; i < 10; ++i) counted += held.Step(0.02, true);
    Check(counted == 1, "a short press does not");
    held.Step(0.02, false);
    for (int i = 0; i < 40; ++i) counted += held.Step(0.02, true, i > 3);
    Check(counted == 1, "nor one that began on something the button was for");

    Machine t;
    t.Step(0.02, {.start = true});
    did = Do::Nothing;
    for (int i = 0; i < 20 && did == Do::Nothing; ++i) did = t.Step(0.02, {.switched = true});
    t.Step(0.02, {.switched = true, .taken = true});
    Check(t.Step(0.02, {.taken = true, .turn = true}) == Do::Cross && t.Now() == State::Crossing,
        "turning is asked for straight across");
    for (int i = 0; i < 20; ++i) t.Step(0.02, {.taken = true, .crossed = true});
    Check(t.Now() == State::In, "and done once the figure has come round");
    t.Step(0.02, {.taken = true, .turn = true});
    Check(t.Step(0.02, {}) == Do::Exit && t.Now() == State::Turning, "refused, they come out");
    did = Do::Nothing;
    for (int i = 0; i < 40 && did == Do::Nothing; ++i) did = t.Step(0.02, {});
    Check(did == Do::Enter && t.Now() == State::Entering, "then goes in the other way, without swapping back");
    t.Step(0.02, {.taken = true});
    t.Step(0.02, {.taken = true, .turn = true});
    did = Do::Nothing;
    for (int i = 0; i < 80 && did == Do::Nothing; ++i) did = t.Step(0.02, {.taken = true});
    Check(did == Do::Exit && t.Now() == State::Turning, "and so they do if it is accepted but nothing moves");
    Check(t.Step(0.02, {.leave = true}) == Do::Nothing && t.Now() == State::Leaving, "leaving while turning leaves");

    Machine p;
    p.Step(0.02, {.start = true});
    did = Do::Nothing;
    for (int i = 0; i < 20 && did == Do::Nothing; ++i) did = p.Step(0.02, {.switched = true});
    p.Step(0.02, {.switched = true, .taken = true});
    Check(p.Step(0.02, {.peek = true}) == Do::Exit && p.Now() == State::Peeking, "leaning or aiming brings them out");
    for (int i = 0; i < 100; ++i) did = p.Step(0.02, {.peek = true});
    Check(p.Now() == State::Peeking, "for as long as it is held");
    did = p.Step(0.02, {});
    Check(did == Do::Enter && p.Now() == State::Entering, "and letting go puts them straight back");
    p.Step(0.02, {.taken = true});
    p.Step(0.02, {.peek = true});
    Check(p.Step(0.02, {}) == Do::Nothing && p.Now() == State::Peeking, "a tap waits for the way out to play");
    p.Step(0.02, {.leave = true, .peek = true});
    did = Do::Nothing;
    for (int i = 0; i < 40 && did == Do::Nothing; ++i) did = p.Step(0.02, {.peek = true});
    Check(did == Do::SwitchBack && p.Now() == State::Out, "and they can still leave while out looking");

    // Between standing and crouched: where they are, and out and in again only if the game will not.
    Machine c;
    c.Step(0.02, {.start = true});
    for (int i = 0; i < 20 && c.Now() != State::Entering; ++i) c.Step(0.02, {.switched = true});
    c.Step(0.02, {.taken = true});
    Machine standing = c;
    Check(c.Step(0.02, {.taken = true, .stance = true}) == Do::Shift && c.Now() == State::Shifting,
        "a change of height is made where they are");
    Do moved = Do::Nothing;
    for (int i = 0; i < 80 && c.Now() == State::Shifting; ++i) {
        const Do did2 = c.Step(0.02, {.taken = true});
        if (did2 != Do::Nothing) moved = did2;
    }
    Check(moved == Do::Nothing && c.Now() == State::In, "without coming out of cover");
    c = standing;
    c.Step(0.02, {.taken = true, .stance = true});
    Check(c.Step(0.02, {}) == Do::Exit && c.Now() == State::Turning, "refused, they come out");
    Do back = Do::Nothing;
    for (int i = 0; i < 40 && back == Do::Nothing; ++i) back = c.Step(0.02, {});
    Check(back == Do::Enter && c.Now() == State::Entering, "and goes straight back in");

    // A wall running from 100 to the left to 60 to the right, and them 40 out from it.
    const Wall ends{0, 40, 0, -1, 60, 100};
    Check(CornerSide(ends, 0, 0, kCornerWalk) == 1, "the nearer corner is gone to");
    Check(CornerSide(Wall{0, 40, 0, -1, 90, 90}, 0, 1.5, kCornerWalk) == 1 &&
        CornerSide(Wall{0, 40, 0, -1, 90, 90}, 0, -1.5, kCornerWalk) == -1, "the camera settles a tie");
    Check(!CornerSide(Wall{0, 40, 0, -1, 200, -1}, 0, 0, kCornerWalk), "a far corner is left");
    const Spot by = AtCorner(ends, 1), by2 = AtCorner(ends, -1);
    Check(std::abs(by.x - (60 - kCornerStand)) < 1e-6 && std::abs(by.y - (40 - kStand)) < 1e-6,
        "just inside the corner, against the wall");
    Check(std::abs(by2.x + (100 - kCornerStand)) < 1e-6, "and the same on the left");
    Check(std::abs(AtCorner(Wall{0, 40, 0, -1, 10, 20}, 1).x + 5) < 1e-6, "in the middle of something narrow");
    Check(ByCorner(ends, 1, 60 - kCornerStand) && !ByCorner(ends, -1, 60 - kCornerStand), "by the one, not the other");
    Check(!ByCorner(Wall{0, 40, 0, -1, -1, 100}, 1, 0), "a wall that goes on has no corner");

    // A single shot gun in blind fire: held until the shot has gone, let go, and held again.
    {
        SingleShots pulls;
        Check(!pulls.Held(false, 0.0), "nothing held, nothing seen");
        Check(pulls.Held(true, 1.0) && pulls.Held(true, 2.0), "held for as long as raising the gun takes");
        pulls.Shot(2.0);
        Check(!pulls.Held(true, 2.1), "let go once it has fired");
        Check(pulls.Held(true, 2.4), "and pulled again if still held");
        pulls.Shot(2.5);
        Check(!pulls.Held(false, 2.6) && !pulls.Held(false, 3.0), "let go for good");
        // A tap is held on for them until its shot goes.
        Check(pulls.Held(true, 5.0) && pulls.Held(false, 5.1) && pulls.Held(false, 6.0), "a tap lasts until the shot");
        pulls.Shot(6.0);
        Check(!pulls.Held(false, 6.1) && !pulls.Held(false, 6.5), "one shot for one tap");
        Check(pulls.Held(true, 8.0) && pulls.Held(false, 8.1) && !pulls.Held(false, 9.7), "a tap with no shot ends");
        // No shot seen at all: let go and try again.
        Check(pulls.Held(true, 20.0) && pulls.Held(true, 21.4), "still held");
        Check(!pulls.Held(true, 21.6) && pulls.Held(true, 22.0), "stuck, so pulled again");
        // Still firing the last shot: the next pull waits until the game has done with it, but not for ever.
        pulls.Shot(22.5);
        Check(!pulls.Held(true, 22.9, true) && !pulls.Held(true, 23.5, true), "waits while the gun is busy");
        Check(pulls.Held(true, 23.7, false), "pulls as soon as it is free");
        pulls.Shot(24.0);
        Check(!pulls.Held(true, 25.7, true) && pulls.Held(true, 25.9, true), "and does not wait for ever");
    }
    // Held down, a single shot gun fires again and again: the game here fires on a fresh pull once it is free.
    {
        SingleShots pulls;
        bool was = false;
        double raised = -1, busy = 0;
        int shots = 0;
        for (double now = 1.0; now < 9.0; now += 1.0 / 60.0) {
            const bool seen = pulls.Held(true, now, now < busy);
            if (seen && !was && now >= busy) raised = now + 0.5;
            if (!seen) raised = -1;
            was = seen;
            if (raised > 0 && now >= raised) { ++shots; busy = now + 0.7; raised = -1; pulls.Shot(now); }
        }
        Check(shots >= 5, "a held trigger keeps firing");
    }

    // Behind something low: a push chooses the way out, and the choice stays.
    Check(OutTheSide(false, -0.9, 0.0, -1) && OutTheSide(false, 0.9, 0.1, 1), "pushed towards the corner, out that side");
    Check(!OutTheSide(true, 0.0, -0.9, 1) && !OutTheSide(true, 0.6, -0.8, -1), "pushed up, over the top");
    Check(OutTheSide(true, 0.0, 0.0, 1) && !OutTheSide(false, 0.0, 0.0, 1), "with the stick resting it stays as it was");
    Check(OutTheSide(true, -0.9, 0.0, 1) && !OutTheSide(false, -0.9, 0.0, 1), "a push the other way leaves it to the turn");
    Check(OutTheSide(true, 0.0, 0.9, 1), "pulling away is not a choice");
    Check(OtherShot("attackStart", true) == "attackStartOver" && OtherShot("attackStartAuto", true) == "attackStartAutoOver",
        "a side shot is turned into one over the top");
    Check(OtherShot("attackStartOver", false) == "attackStart" && !OtherShot("attackStartOver", true),
        "and back, and one already right is left alone");
    Check(OtherShot("AttackStart", true) == "attackStartOver", "capitals make no difference");
    Check(!OtherShot("attackRelease", true) && !OtherShot("sneakStart", false), "nothing else is touched");

    std::cout << passed << " passed, " << failed << " failed\n";
    return failed ? 1 : 0;
}
