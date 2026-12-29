#include "PoseCore.h"
#include "SelectCore.h"
#include "MoveCore.h"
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
    CHECK(WantedLook(0, 0.5, 0).yaw > 0 && WantedLook(0, -0.5, 0).yaw < 0);
    CHECK(WantedLook(0, 1.8, 0).yaw == kHeadYaw && WantedLook(0, 3.0, 0).yaw == 0);
    CHECK(std::abs(WantedLook(3.1, -3.1, 0).yaw - (2 * std::numbers::pi - 6.2)) < 1e-9);

    CHECK(HeadTurn(0, 0) == 0 && std::abs(HeadTurn(0, 1.0) - 1.0) < 1e-9);
    CHECK(std::abs(HeadTurn(0.6, 0.9) - 0.3) < 1e-9);             // not added on top of the animation
    CHECK(std::abs(HeadTurn(2.0, 0) - (kMostHeadTurn - 2.0)) < 1e-9);
    CHECK(std::abs(HeadTurn(-2.0, 0) - (2.0 - kMostHeadTurn)) < 1e-9);
    CHECK(HeadTurn(0.8, 0) == 0);
    CHECK(HeadNod(0, 0) == 0 && std::abs(HeadNod(0.7, 0) - (kHeadDown - 0.7)) < 1e-9);
    CHECK(std::abs(HeadNod(0.2, 0.25) - 0.05) < 1e-9);
    {
        // A bent leg stretched: the bones keep their length and the foot gets where it was asked to.
        const Vec hip{0, 0, 40}, knee{20, 0, 25}, foot{5, 0, 5}, target{5, 0, -5};
        const Vec k = Knee(hip, knee, foot, target);
        CHECK(std::abs(Length(k - hip) - Length(knee - hip)) < 1e-6);
        CHECK(std::abs(Length(target - k) - Length(foot - knee)) < 1e-6);
        CHECK(k.x > 0);
        const Vec turned = Apply(Between(knee - hip, k - hip), knee - hip);
        CHECK(Length(turned - (k - hip)) < 1e-6);
    }

    using Scintilla::Select::Candidate;
    using Scintilla::Select::Pick;
    std::vector<Candidate> things{{1, 0.1, 100, 0}, {2, 0.1, 60, 0}};
    CHECK(Pick(things, 0) == 2);
    things = {{1, 0.1, 80, 0}, {2, 0.1, 60, 0}};
    CHECK(Pick(things, 1) == 1);  // held on to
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

    std::printf("pose tests passed\n");
    return 0;
}
