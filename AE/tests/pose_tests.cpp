#include "PoseCore.h"
#include "SelectCore.h"
#include "MoveCore.h"
#include "../src/PadSlots.h"
#include <cstdio>
#include <vector>

#define CHECK(x) do { if (!(x)) { std::printf("failed line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main() {
    using namespace Scintilla::Pose;
    const auto near = [](Vec a, Vec b) { return std::abs(a.x - b.x) + std::abs(a.y - b.y) + std::abs(a.z - b.z) < 1e-9; };
    const double quarter = std::numbers::pi / 2;
    // Turning up about "forward" tips to the right; about "right", backwards.
    CHECK(near(Apply(AboutAxis(Forward(0), quarter), {0, 0, 1}), Right(0)));
    CHECK(near(Apply(AboutAxis(Right(0), -quarter), {0, 0, 1}), Forward(0)));
    // A clockwise heading is a negative turn about up.
    CHECK(near(Apply(AboutAxis({0, 0, 1}, -quarter), Forward(0)), Forward(quarter)));

    // Either storage convention is recognised, and the bone ends up turned the same way in the world.
    const Mat truth = AboutAxis({0, 0, 1}, 0.7), turn = AboutAxis({1, 0, 0}, 0.3);
    const Vec local{3, 1, 2};
    for (const bool transposed : {false, true}) {
        const Mat stored = transposed ? Transpose(truth) : truth;
        CHECK(Transposed(stored, {}, 1.0, local, Apply(truth, local)) == transposed);
        const Mat after = Turned(stored, turn, transposed);
        CHECK(near(Apply(transposed ? Transpose(after) : after, local), Apply(turn, Apply(truth, local))));
    }

    CHECK(WantedLean(350, 3, 0).roll > 0 && WantedLean(350, -3, 0).roll < 0);
    CHECK(WantedLean(0, 3, 0).roll == 0 && WantedLean(350, 100, 1e6).roll == kMostRoll);
    CHECK(WantedLean(350, 0, 500).pitch > 0);
    {
        HeadHold hold;
        CHECK(WantedLook(hold, 0, 0.5, 0).yaw == 0.5 && WantedLook(hold, 0, -0.5, 0).yaw == -0.5);
        CHECK(std::abs(WantedLook(hold, 3.1, -3.1, 0).yaw - (2 * std::numbers::pi - 6.2)) < 1e-9);
        // Past the limit it holds there, all the way round the back, and does not flick across.
        CHECK(WantedLook(hold, 0, 1.8, 0).yaw == kHeadYaw && WantedLook(hold, 0, 3.0, 0).yaw == kHeadYaw);
        CHECK(WantedLook(hold, 0, -3.0, 0).yaw == kHeadYaw && WantedLook(hold, 0, -2.3, 0).yaw == kHeadYaw);
        CHECK(WantedLook(hold, 0, -2.0, 0).yaw == -kHeadYaw && WantedLook(hold, 0, -3.0, 0).yaw == -kHeadYaw);
        CHECK(WantedLook(hold, 0, 3.0, 0.3).pitch == 0 && WantedLook(hold, 0, 0.5, 0.2).pitch > 0);
    }

    CHECK(HeadTurn(0, 0) == 0 && std::abs(HeadTurn(0, 1.0) - 1.0) < 1e-9);
    CHECK(std::abs(HeadTurn(0.6, 0.9) - 0.3) < 1e-9);             // not added on top of the animation
    CHECK(std::abs(HeadTurn(2.0, 0) - (kMostHeadTurn - 2.0)) < 1e-9);
    CHECK(std::abs(HeadTurn(-2.0, 0) - (2.0 - kMostHeadTurn)) < 1e-9);
    CHECK(HeadTurn(0.8, 0) == 0);
    CHECK(NodExcess(0.1, 0.1) == 0 && std::abs(NodExcess(0.2, 0.3) - (kHeadDown - 0.5)) < 1e-9);
    {
        const Mat from = AboutAxis({0, 0, 1}, 0.2), to = AboutAxis({0, 0, 1}, 1.0);
        const Vec half = Apply(Blend(from, to, 0.5), {1, 0, 0}), want = Apply(AboutAxis({0, 0, 1}, 0.6), {1, 0, 0});
        CHECK(std::abs(half.x - want.x) < 1e-9 && std::abs(half.y - want.y) < 1e-9);
        CHECK(std::abs(Apply(Blend(from, from, 0.3), {1, 0, 0}).x - std::cos(0.2)) < 1e-9);
    }

    using Scintilla::Select::Candidate;
    using Scintilla::Select::Pick;
    {
        // After a pickup: the closest thing all round, until the camera, the player or a stick moves.
        const Candidate behind{1, 3.0, 40, 0}, ahead{2, 0.1, 120, 0};
        const Candidate both[] = {behind, ahead};
        CHECK(Pick(both, 0) == 2 && Pick(both, 0, true) == 1);
        Scintilla::Select::Gather gather;
        gather.Taken(1.0, 0, 0);
        gather.Step(1.01, 5, 0, 0.1);
        CHECK(gather.on);
        gather.Step(1.2, 0, 0, 0);
        CHECK(!gather.on);
        gather.Taken(1.0, 0, 0);
        gather.Step(1.0, 40, 0, 0);
        CHECK(!gather.on);
        gather.Taken(1.0, 0, 0);
        gather.Step(1.0, 0, 0, 0.6);
        CHECK(!gather.on);
    }

    std::vector<Candidate> things{{1, 0.1, 100, 0}, {2, 0.1, 60, 0}};
    CHECK(Pick(things, 0) == 2);
    things = {{1, 0.1, 61, 0}, {2, 0.1, 60, 0}};
    CHECK(Pick(things, 1) == 1);  // a near tie is left with what was offered
    things = {{1, 0.05, 180, 0}, {2, 0.4, 60, 0}};
    CHECK(Pick(things, 0) == 1);  // what is aimed at beats what is merely near
    things = {{1, 0.2, 80, 0, 0}, {2, 0.2, 80, 0, 150}};
    CHECK(Pick(things, 0) == 2);  // the more valuable of two alike
    things = {{1, 0.9, 80, 0}};
    CHECK(Pick(things, 0) == 0);  // too far from the middle of the screen
    CHECK(Pick(things, 0, false, 1.0) == 1);  // unless the player allows rougher aim
    things[0].crosshair = true;
    CHECK(Pick(things, 0) == 1);  // or the game's own ray is on it
    things = {{1, 2.0, 50, 0}, {2, 0.1, 400, 0}};
    CHECK(Pick(things, 0) == 0);
    things = {{1, 0.2, 60, 0.5}, {2, 0.2, 80, 0.0}};
    CHECK(Pick(things, 0) == 2);  // a thing to pick up before a chair

    using namespace Scintilla::Movement;
    Situation s{true, true, true, true, false, false, false};
    s.holstering = true;
    CHECK(Decide(s, Mode::Strafe) == Mode::Strafe && Decide(s, Mode::Free) == Mode::Free);
    CHECK(Decide(s, Mode::Off) == Mode::Off);
    s.weaponOut = false;
    CHECK(Decide(s, Mode::Free) == Mode::Off);

    {
        using namespace Scintilla::Select;
        // Stepping goes down the ranking through what is in reach and in view, and round again.
        const std::vector<Candidate> around{{1, 0.3, 80, 0}, {2, 0.5, 90, 0}, {3, 0.1, 60, 0}, {4, 2.0, 60, 0},
            {5, 0.0, 400, 0}};
        const auto order = InView(around);
        CHECK((order == std::vector<std::uint32_t>{3, 1, 2}));
        CHECK(After(order, 3) == 1 && After(order, 2) == 3 && After(order, 99) == 3 && After({}, 1) == 0);
    }
    {
        Scintilla::Pad::Slots slots;
        CHECK(slots.Ask(0, 0.0) && slots.Ask(3, 0.0) && !slots.Ask(4, 0.0));
        slots.Answer(0, true, 0.0);
        slots.Answer(1, false, 0.0);
        CHECK(slots.Ask(0, 0.001) && !slots.Ask(1, 0.5) && slots.Ask(1, 2.5));
        slots.Answer(0, false, 3.0);
        CHECK(!slots.Ask(0, 3.1));
    }
    {
        // Circle prompts: plainer the closer the character comes, and none past their range.
        using namespace Scintilla::Select;
        CHECK(MarkOpacity(0) == 0.75 && MarkOpacity(105) == 0.75);
        CHECK(std::abs(MarkOpacity(210) - 0.5) < 1e-9);                     // half solid at 3 m
        CHECK(MarkOpacity(500) < 0.5 && MarkOpacity(500) > MarkOpacity(700));
        CHECK(MarkOpacity(840) < 0.2 && MarkOpacity(kMarkRange) == 0.0 && MarkOpacity(5000) == 0.0);
        for (double d = 0; d < kMarkRange; d += 10) CHECK(MarkOpacity(d) >= MarkOpacity(d + 10));
        Sighting seen;
        CHECK(!seen.shown);             // nothing before it has been looked along
        seen.Checked(false);
        CHECK(!seen.shown);
        seen.Checked(true);
        CHECK(seen.shown);
        seen.Checked(false);
        CHECK(seen.shown);              // one graze does not make it blink
        seen.Checked(false);
        CHECK(!seen.shown);
    }
    // Into a climb, back on the way down, nothing when barely moving, and never far.
    CHECK(SlopeLean(0.3, 300) > 0 && SlopeLean(-0.3, 300) < 0 && SlopeLean(0.3, 0) == 0);
    CHECK(SlopeLean(5, 300) == kMostClimb && SlopeLean(-5, 300) == -kMostDescent);
    {
        // A head the animation has already turned, then nodded: nodded about its own side it stays level, and nodded
        // about the body's side it rolls over.
        using namespace Scintilla::Pose;
        const double turned = -0.67;
        const Vec side = Right(turned);  // the head's own side, level to start with
        const Vec own = Apply(HeadAim(0, turned, 0, 0.25), side);
        const Vec body = Apply(HeadAim(0, 0, 0, 0.25), side);
        CHECK(std::abs(own.z) < 1e-9 && std::abs(body.z) > 0.1);
        CHECK(std::abs(Apply(HeadAim(0, turned, 0.4, 0.25), side).z) < 1e-9);
        CHECK(HeadLeftToStance(true, true) && !HeadLeftToStance(true, false) && !HeadLeftToStance(false, true));
    }
    {
        using namespace Scintilla::Select;
        Candidate clear{1, 0.1, 100, 0}, covered{2, 0.1, 100, 0};
        covered.hidden = 0.75;
        const Candidate two[]{covered, clear};
        CHECK(Score(covered) > Score(clear) && Pick(two, 0) == 1 && Pick(two, 2) == 1 && Pick(two, 0, true) == 1);
        Candidate nearer{3, 0.0, 40, 0};       // closer and dead ahead, but barely in view
        const Candidate open{2, 0.05, 100, 0};
        const Candidate before[]{nearer, open};
        CHECK(Pick(before, 0) == 3);
        nearer.hidden = 1.0;
        const Candidate either[]{nearer, open};
        CHECK(Pick(either, 0) == 2);
        // The frame: a box's corners come down to their outline, points inside it dropped, then pushed out.
        const auto outline = Hull({{0, 0}, {10, 0}, {10, 10}, {0, 10}, {5, 5}, {2, 8}, {10, 10}});
        CHECK(outline.size() == 4);
        const auto wider = Padded(outline, 2.0);
        double low = 0, high = 0;
        for (const auto& p : wider) { low = std::min(low, p.first); high = std::max(high, p.first); }
        CHECK(low < -1.0 && high > 11.0);
        CHECK(Hull({{1, 1}, {2, 2}}).empty() && Hull({{1, 1}, {2, 2}, {3, 3}}).empty() && Padded({}, 3).empty());
    }
    std::printf("pose tests passed\n");
    return 0;
}
