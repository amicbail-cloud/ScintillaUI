#include "PluginState.h"
#include "Pose.h"
#include "InspectCore.h"
#include "GrabCore.h"
#include "Movement.h"
#include "Select.h"
#include "Grab.h"
#include "GrabCore.h"
#include "TouchCore.h"
#include "Body.h"
#include "LockOn.h"
#include "TakeCover.h"
#include "Live.h"
#include <functional>
#include <utility>

// The character's skeleton is one flat array of bones, rebuilt from the animation on every update pass. After a pass,
// the chosen bone and everything hanging off it are turned about that bone; before the next, they are put back.
// Hooking the passes follows Fusion Framework's BoneTree (github.com/wushen233/fusion-framework-fo4, GPL-3.0).
namespace Scintilla::Plugin {
namespace {
using namespace Scintilla::Pose;

bool leanWanted = true, touchWanted = true, slopeWanted = true, braceWanted = true, installed = false;
std::atomic<bool> shapesWanted{false};
std::atomic<double> chestTurn{100.0};  // in cover, the chest against the heading; past any angle when not known
std::atomic<int> coverNote{0};  // updates left before writing down how cover has them standing
int headMode = 1;

// Written on the main thread, read by whichever thread updates the skeleton.
std::atomic<const RE::NiAVObject*> playerModel{nullptr};
std::atomic<bool> limitHead{false}, limitNod{false};
std::atomic<float> bodyYaw{0}, roll{0}, pitch{0}, lookYaw{0}, lookPitch{0};
std::atomic<float> feet{0};
std::atomic<float> placeX{0}, placeY{0};  // where the game has them
constexpr double kHeadSettle = 1.5;  // after cover, before the head is ours again
std::atomic<bool> upright{false}, itemNamed{false};  // for the note below
// Each hand reaching for a wall, left then right: how far it has got, a point on the wall, the way into it, and how
// much the wall is one ahead.
struct Reach { std::atomic<float> amount{0}, x{0}, y{0}, z{0}, east{0}, north{0}, ahead{0}, low{0}; };
Reach reach[2];
std::atomic<int> storage{-1};                       // how the engine stores rotations, once a bone has shown it
// Main thread only.
Lean lean;
Look look;
Touch touch;
Press press;
HeadHold headHold;
double lastYaw = 0, lastSpeed = 0, smoothedAcceleration = 0, grade = 0, recentSpeed = 0;
RE::NiPoint3 lastPlace;
bool have = false;

struct Changed { int index; RE::NiTransform was, set; };
std::mutex guard;
std::vector<Changed> changed;
RE::BSFlattenedBoneTree* changedTree = nullptr;
thread_local int depth = 0;

Mat Read(const RE::NiMatrix3& m) {
    Mat out{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) out[i][j] = m.entry[i][j];
    return out;
}
void Write(const Mat& in, RE::NiMatrix3& m) {
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) m.entry[i][j] = static_cast<float>(in[i][j]);
}
Vec Read(const RE::NiPoint3& p) { return {p.x, p.y, p.z}; }

bool PlayerTree(const RE::BSFlattenedBoneTree& tree) {
    const auto* model = playerModel.load();
    if (!model) return false;
    int steps = 0;
    for (const RE::NiAVObject* at = &tree; at && steps < 8; at = at->parent, ++steps)
        if (at == model) return true;
    return false;
}

// Puts back anything the last pass turned that this one has not rebuilt.
void Restore(RE::BSFlattenedBoneTree& tree) {
    if (changedTree != &tree || !tree.bone) return;
    // Newest first: a bone turned twice has to be unwound in the other order.
    for (auto it = changed.rbegin(); it != changed.rend(); ++it) {
        const auto& c = *it;
        if (c.index >= tree.boneCount) continue;
        auto& world = tree.bone[c.index].world;
        if (world.translate == c.set.translate) world = c.was;
    }
    changed.clear();
}

bool Under(const RE::BSFlattenedBoneTree& tree, int bone, int ancestor) {
    for (int steps = 0; bone >= 0 && bone < tree.boneCount && steps < 64; ++steps) {
        if (bone == ancestor) return true;
        bone = tree.bone[bone].parent;
    }
    return false;
}

// Which way round the engine stores rotations. A bone close to its parent says nothing, so the first that does is kept.
bool Stored(const RE::BSFlattenedBoneTree& tree, int bone, int parent) {
    if (const int known = storage.load(); known >= 0) return known != 0;
    const auto& above = tree.bone[parent].world;
    const Mat rotate = Read(above.rotate);
    const Vec from = Read(above.translate), local = Read(tree.bone[bone].local.translate),
        to = Read(tree.bone[bone].world.translate);
    const bool guess = Transposed(rotate, from, above.scale, local, to);
    const double plain = Length(from + Apply(rotate, local) * above.scale - to);
    const double swapped = Length(from + Apply(Transpose(rotate), local) * above.scale - to);
    if (std::abs(plain - swapped) > 2.0) storage = guess ? 1 : 0;
    return guess;
}

// Turns a bone, and all that hangs from it, about the bone's own place; or about `about`, and then moved by `by`.
void Turn(RE::BSFlattenedBoneTree& tree, const RE::BSFixedString& name, const Mat& turn,
    std::optional<Vec> about = std::nullopt, Vec by = {}) {
    int root = -1;
    for (int i = 0; i < tree.boneCount; ++i)
        if (tree.bone[i].name == name) { root = i; break; }
    if (root < 0) return;
    const int parent = tree.bone[root].parent;
    if (parent < 0 || parent >= tree.boneCount) return;
    const bool transposed = Stored(tree, root, parent);
    const Vec pivot = about ? *about : Read(tree.bone[root].world.translate);
    for (int i = 0; i < tree.boneCount; ++i) {
        if (!Under(tree, i, root)) continue;
        auto& world = tree.bone[i].world;
        const RE::NiTransform was = world;
        const Vec at = pivot + Apply(turn, Read(world.translate) - pivot) + by;
        Write(Turned(Read(world.rotate), turn, transposed), world.rotate);
        world.translate = {static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z)};
        changed.push_back({i, was, world});
    }
}

// How far the head is turned from the body as it stands. Which of the bone's own axes is its face is learnt from
// play: over many updates it is the one that points the way the body does.
struct Facing { double turn = 0, nod = 0; };
std::optional<Facing> HeadFacing(const RE::BSFlattenedBoneTree& tree, const RE::BSFixedString& name, double heading) {
    static double score[3]{};
    static int seen = 0;
    int bone = -1;
    for (int i = 0; i < tree.boneCount; ++i)
        if (tree.bone[i].name == name) { bone = i; break; }
    if (bone < 0) return std::nullopt;
    const int parent = tree.bone[bone].parent;
    if (parent < 0 || parent >= tree.boneCount) return std::nullopt;
    const auto& above = tree.bone[parent].world;
    const bool transposed = Transposed(Read(above.rotate), Read(above.translate), above.scale,
        Read(tree.bone[bone].local.translate), Read(tree.bone[bone].world.translate));
    Mat world = Read(tree.bone[bone].world.rotate);
    if (transposed) world = Transpose(world);
    const Vec ahead = Forward(heading), across = Right(heading);
    if (seen < 600) {
        for (int j = 0; j < 3; ++j) score[j] += world[0][j] * ahead.x + world[1][j] * ahead.y;
        if (++seen == 60) spdlog::info("Pose: head axes {:.0f} {:.0f} {:.0f}", score[0], score[1], score[2]);
    }
    if (seen < 30) return std::nullopt;
    int face = 0;
    for (int j = 1; j < 3; ++j)
        if (std::abs(score[j]) > std::abs(score[face])) face = j;
    const double sign = score[face] < 0 ? -1.0 : 1.0;
    const double x = sign * world[0][face], y = sign * world[1][face];
    if (std::hypot(x, y) < 0.2) return std::nullopt;  // looking straight up or down says nothing
    return Facing{std::atan2(x * across.x + y * across.y, x * ahead.x + y * ahead.y),
        std::atan2(-sign * world[2][face], std::hypot(x, y))};
}

int Find(const RE::BSFlattenedBoneTree& tree, const RE::BSFixedString& name) {
    for (int i = 0; i < tree.boneCount; ++i)
        if (tree.bone[i].name == name) return i;
    return -1;
}

// Carries the turned bones to the nodes that hang meshes and the weapon.
void Settle(RE::BSFlattenedBoneTree& tree, RE::NiUpdateData& data) {
    std::vector<RE::NiAVObject*> nodes;
    for (const auto& c : changed)
        if (auto* node = tree.bone[c.index].node.get()) nodes.push_back(node);
    const auto ours = [&](const RE::NiAVObject* o) { return std::find(nodes.begin(), nodes.end(), o) != nodes.end(); };
    for (const auto& c : changed)
        if (auto* node = tree.bone[c.index].node.get()) {
            node->world = tree.bone[c.index].world;
            for (auto& child : node->children)
                if (child && !ours(child.get())) child->Update(data);
        }
}

// The character has been seen to stoop at things on the floor. This notes when the animation itself brings the head
// low while standing at ease, and what was going on, before anything here touches a bone.
void NoteStoop(const RE::BSFlattenedBoneTree& tree, const RE::BSFixedString& head) {
    static bool low = false, typical = false;
    static int notes = 0, standing = 0;
    const int bone = upright.load() ? Find(tree, head) : -1;
    if (bone < 0) { low = false; return; }
    const double height = tree.bone[bone].world.translate.z - feet.load();
    if (!typical && ++standing == 200) {
        typical = true;
        spdlog::info("Pose: head stands {:.0f} above the feet", height);
    }
    const bool now = height < (low ? 100.0 : 92.0);
    if (now && !low && notes < 30) {
        ++notes;
        spdlog::info("Pose: stooped, head {:.0f} above the feet, item named {}, head tracking {}, head turn {:.2f} "
            "down {:.2f}", height, itemNamed.load(), headMode, lookYaw.load(), lookPitch.load());
    }
    low = now;
}

// Where the animation and our turns have the head, against where they stand.
void NoteHead(const RE::BSFlattenedBoneTree& tree, const RE::BSFixedString& head) {
    const int bone = Find(tree, head);
    if (bone < 0) return;
    const auto& at = tree.bone[bone].world.translate;
}

// The wall they are in cover against, set each update and read by whichever thread updates the skeleton.
std::mutex coverGuard;
std::optional<Scintilla::TakeCover::Wall> coverAgainst;

// The cover animations are played wherever the character happens to stand, and the game will not let them stand right
// against a wall. So the whole figure is drawn the rest of the way: until its body touches, and off a corner. Only the
// amount is worked out here. The figure is moved as one by the step that leans it (Cover.cpp), so that the gun, and
// anything else hung on a hand, comes with it. The forearms are not counted: in firing round a corner they reach past
// it, and should.
std::atomic<float> pressX{0}, pressY{0};

void PressToWall(RE::BSFlattenedBoneTree& tree) {
    namespace TC = Scintilla::TakeCover;
    static TC::Spot shift;
    static int pressed = 0;
    std::optional<TC::Wall> wall;
    {
        std::scoped_lock lock{coverGuard};
        wall = coverAgainst;
    }
    TC::Spot want;
    const auto* model = playerModel.load();
    if (wall && model) {
        static const RE::BSFixedString names[]{"HEAD", "Chest", "Pelvis", "LArm_UpperArm", "RArm_UpperArm"};
        constexpr double wide[]{6.5, 10.0, 9.0, 5.0, 5.0};
        // How far the figure has already been moved from where the game has it: taken back off the bones.
        double movedX = model->world.translate.x - placeX.load(), movedY = model->world.translate.y - placeY.load();
        if (std::hypot(movedX, movedY) > 2 * TC::kMostPress) movedX = movedY = 0;
        std::vector<TC::Part> parts;
        for (int i = 0; i < 5; ++i)
            if (const int bone = Find(tree, names[i]); bone >= 0) {
                const auto& at = tree.bone[bone].world.translate;
                parts.push_back({at.x - movedX, at.y - movedY, wide[i]});
            }
        want = TC::Press(*wall, parts);
        if (++pressed == 90)
            spdlog::info("Take cover: figure drawn {:.0f} toward the wall", -(want.x * wall->nx + want.y * wall->ny));
    } else
        pressed = 0;
    shift.x += (want.x - shift.x) * 0.15;
    shift.y += (want.y - shift.y) * 0.15;
    const bool none = std::hypot(shift.x, shift.y) < 0.05;
    pressX = none ? 0.0F : static_cast<float>(shift.x);
    pressY = none ? 0.0F : static_cast<float>(shift.y);
}

std::mutex takeGuard;
TakePose taking;
HandSpot takingHand;
GunPose gunPose;                   // under takeGuard

// The bones of one arm, left then right.
enum { kUpper, kFore, kTwist, kOuterTwist, kHand, kThumb, kIndex, kMiddle, kLittle, kCount };
const RE::BSFixedString& ArmBone(int side, int which) {
    static const RE::BSFixedString names[2][kCount] = {
        {"LArm_UpperArm", "LArm_ForeArm1", "LArm_ForeArm2", "LArm_ForeArm3", "LArm_Hand", "LArm_Finger13", "LArm_Finger21",
            "LArm_Finger31", "LArm_Finger51"},
        {"RArm_UpperArm", "RArm_ForeArm1", "RArm_ForeArm2", "RArm_ForeArm3", "RArm_Hand", "RArm_Finger13", "RArm_Finger21",
            "RArm_Finger31", "RArm_Finger51"}};
    return names[side < 0 ? 0 : 1][which];
}
const RE::BSFixedString& Joint(int side, int finger, int joint) {
    static const auto all = [] {
        std::array<std::array<std::array<RE::BSFixedString, 3>, 4>, 2> out;
        for (int hand = 0; hand < 2; ++hand)
            for (int f = 0; f < 4; ++f)
                for (int j = 0; j < 3; ++j)
                    out[hand][f][j] =
                        RE::BSFixedString{std::format("{}Arm_Finger{}{}", hand == 0 ? 'L' : 'R', f + 2, j + 1).c_str()};
        return out;
    }();
    return all[side < 0 ? 0 : 1][finger][joint];
}

// Where each arm's elbow and forearm were left, so a turn near half a circle carries on the same way round.
struct ArmMemory { double swivel = 0, twist = 0; bool set = false; };

// The bones of an arm, if this skeleton has it as expected.
std::optional<std::array<int, kCount>> WholeArm(const RE::BSFlattenedBoneTree& tree, int side) {
    std::array<int, kCount> at{};
    for (int i = 0; i < kCount; ++i) at[i] = Find(tree, ArmBone(side, i));
    for (int i = 0; i < kCount; ++i)
        if (at[i] < 0 && i != kTwist && i != kOuterTwist) return std::nullopt;
    if (!Under(tree, at[kHand], at[kFore]) || !Under(tree, at[kFore], at[kUpper])) return std::nullopt;
    return at;
}
Vec Place(const RE::BSFlattenedBoneTree& tree, int bone) { return Read(tree.bone[bone].world.translate); }
HandWays HandOf(const RE::BSFlattenedBoneTree& tree, const std::array<int, kCount>& at) {
    return Ways(Place(tree, at[kHand]), Place(tree, at[kIndex]), Place(tree, at[kMiddle]), Place(tree, at[kLittle]),
        Place(tree, at[kThumb]));
}

struct ArmAsk {
    std::function<Vec(const HandWays&)> wrist;  // where the wrist goes for a hand lying a given way
    HandWays grip;
    double share = 1;                           // of the way from where the animation has the arm
    double turn = 1;                            // of the way the elbow goes round to its place
    std::optional<Vec> pole;                    // which way the elbow goes; chosen from the reach if not given
    bool limited = true;                        // the wrist and forearm go no further than they can
};

// Puts a wrist where it is asked for, the elbow out of the way, and the hand as near the way asked as a wrist allows.
void SolveArm(RE::BSFlattenedBoneTree& tree, const std::array<int, kCount>& at, int side, const ArmAsk& ask,
    Vec forward, ArmMemory& memory, ArmReport* report) {
    const auto& arm = [&](int i) -> const RE::BSFixedString& { return ArmBone(side, i); };
    const auto place = [&](int i) { return Place(tree, at[i]); };
    const Vec outward = Right(std::atan2(forward.x, forward.y)) * static_cast<double>(side);
    const Vec shoulder = place(kUpper), rest = place(kHand);
    const double length = Length(place(kFore) - shoulder) + Length(rest - place(kFore));
    const auto reach = [&](Vec wrist) {
        const Vec aim = rest + (wrist - rest) * ask.share;
        Turn(tree, arm(kFore),
            Matrix(BendElbow(shoulder, place(kFore), place(kHand), Length(aim - shoulder), forward)));
        Turn(tree, arm(kUpper), Matrix(Point(place(kHand) - shoulder, aim - shoulder)));
    };
    const Vec wanted = ask.wrist(ask.grip);
    reach(wanted);

    const Vec along = Unit(place(kHand) - shoulder);
    const Vec pole = ask.pole ? *ask.pole : ElbowPole(along, forward, outward);
    double swivel = AngleAbout(along, place(kFore) - shoulder, pole);
    double jump = 0;
    if (memory.set) {
        swivel = Unwrap(memory.swivel, swivel);
        jump = std::abs(std::remainder(swivel - memory.swivel, 2.0 * std::numbers::pi));
    }
    memory.swivel = swivel;
    Turn(tree, arm(kUpper), AboutAxis(along, swivel * ask.turn));

    const auto forearmWay = [&] { return Unit(place(kHand) - place(kFore)); };
    HandWays grip = ask.grip;
    if (ask.limited) {
        grip = BentNoFurther(ask.grip, forearmWay());
        if (Dot(Unit(grip.fingers), Unit(ask.grip.fingers)) < 0.999) {
            reach(ask.wrist(grip));  // the hand lies differently, so the wrist goes somewhere a little different
            grip = BentNoFurther(ask.grip, forearmWay());
        }
    }
    const Vec forearm = forearmWay();
    double twist = AngleAbout(forearm, HandOf(tree, at).palm, grip.palm);
    if (memory.set) twist = Unwrap(memory.twist, twist);
    memory.twist = twist;
    memory.set = true;
    if (report) {
        report->reach = std::max(report->reach, length > 1 ? Length(wanted - shoulder) / length : 0.0);
        report->wrist = std::max(report->wrist,
            std::acos(std::clamp(Dot(Unit(ask.grip.fingers), forearm), -1.0, 1.0)));
        report->twist = std::max(report->twist, std::abs(twist));
        report->jump = std::max(report->jump, jump);
    }
    const double most = ask.limited ? kTwistMost : std::numbers::pi;
    const double turned = std::clamp(twist, -most, most);
    if (std::abs(twist - turned) > 1e-6) {
        const Mat back = AboutAxis(forearm, turned - twist);
        grip = {Apply(back, grip.fingers), Apply(back, grip.palm)};
    }
    // The twist is shared along the forearm, a third and then two thirds, so the wrist is not wrung thin.
    if (at[kTwist] >= 0 || at[kOuterTwist] >= 0) {
        const double by = turned * ask.share;
        const bool nested = at[kTwist] >= 0 && at[kOuterTwist] >= 0 && Under(tree, at[kOuterTwist], at[kTwist]);
        if (at[kTwist] >= 0) Turn(tree, arm(kTwist), AboutAxis(forearm, by * (at[kOuterTwist] >= 0 ? 1.0 / 3 : 0.5)));
        if (at[kOuterTwist] >= 0) Turn(tree, arm(kOuterTwist), AboutAxis(forearm, by * (nested ? 1.0 / 3 : 2.0 / 3)));
    }
    Turn(tree, arm(kHand), Matrix(Axis(Between(HandOf(tree, at), grip)), ask.share));
}

ArmReport armReport;  // under takeGuard

// Reaches an arm out for something: the back twists and tips as told, the elbow takes up the distance,
// and the hand takes hold the way the reach brings it, and carries the thing back to the hip.
void TakeArm(RE::BSFlattenedBoneTree& tree, double heading) {
    static ArmMemory memory;
    TakePose t;
    {
        std::scoped_lock lock{takeGuard};
        t = taking;
        takingHand.known = false;
    }
    if (t.arm < 0.01) { memory = {}; return; }
    const auto found = WholeArm(tree, t.side);
    static const RE::BSFixedString spine1{"SPINE1"}, spine2{"SPINE2"};
    const int base = Find(tree, spine1);
    if (!found || base < 0) return;
    const auto& at = *found;
    const auto place = [&](int i) { return Place(tree, at[i]); };
    const double s = std::clamp(t.arm, 0.0, 1.0);
    const Vec up{0, 0, 1}, goal{t.x, t.y, t.z};

    const Mat twist = AboutAxis(up, -t.twist * s / 2);
    Turn(tree, spine1, twist);
    Turn(tree, spine2, twist);
    const double bend = t.lean * s * (1.0 - t.travel);
    if (bend > 0.002) {
        const Mat half = AboutAxis(Right(t.toward), -bend / 2);
        Turn(tree, spine1, half);
        Turn(tree, spine2, half);
        // The head stays up to watch the hand rather than going down with the back.
        static const RE::BSFixedString neck{"Neck"};
        Turn(tree, neck, AboutAxis(Right(t.toward), bend * 0.6));
        // The other arm goes on hanging as it did, rather than swinging back with the chest.
        const auto& other = ArmBone(-t.side, kUpper);
        if (Find(tree, other) >= 0) Turn(tree, other, AboutAxis(Right(t.toward), bend));
    }

    const Vec forward = Forward(heading), outward = Right(heading) * static_cast<double>(t.side);
    const auto grip = Scintilla::Grab::Carried({t.fingers, t.palm}, t.travel, forward, outward);
    ArmAsk ask;
    ask.grip = {grip.fingers, grip.palm};
    ask.wrist = [&](const HandWays& hand) { return goal - hand.fingers * 6.0 - hand.palm * t.under; };
    ask.share = s;
    ask.turn = s;
    ArmReport report;
    SolveArm(tree, at, t.side, ask, forward, memory, &report);

    const auto ways = [&] { return HandOf(tree, at); };
    const Vec fingers = ways().fingers, palm = ways().palm;
    // The fingers cup the thing, more at each joint, and less the bigger it is so they stay out of it.
    const double cup = std::clamp(0.85 - (t.under - 1.5) * 0.07, 0.25, 0.8);
    const Vec across = Unit(Cross(fingers, palm), outward);
    constexpr double kClose[3] = {0.35, 0.9, 1.6};
    for (int finger = 0; finger < 4; ++finger) {
        Turning last;
        for (int joint = 0; joint < 3; ++joint) {
            const int here = Find(tree, Joint(t.side, finger, joint));
            const int next = joint < 2 ? Find(tree, Joint(t.side, finger, joint + 1)) : -1;
            if (here >= 0 && next >= 0) {
                const Vec now = Unit(Read(tree.bone[next].world.translate) - Read(tree.bone[here].world.translate));
                const Vec curled = fingers + palm * (kClose[joint] * cup * t.curl) + across * Dot(now, across);
                last = Point(now, Unit(curled));
            }
            if (here >= 0) Turn(tree, Joint(t.side, finger, joint), Matrix(last, 0.85 * s));
        }
    }

    const auto held = ways();
    std::scoped_lock lock{takeGuard};
    takingHand = {true, place(kHand), held.fingers, held.palm};
    armReport.reach = std::max(armReport.reach, report.reach);
    armReport.wrist = std::max(armReport.wrist, report.wrist);
    armReport.twist = std::max(armReport.twist, report.twist);
    armReport.jump = std::max(armReport.jump, report.jump);
}

// Turns the gun in their hands, and the arms with it. The right hand is taken round first, and the gun with it; the left
// is then put back on the gun where it was, so neither hand comes off it. With nothing asked this changes nothing.
void TurnGun(RE::BSFlattenedBoneTree& tree, double heading) {
    static ArmMemory memories[2];
    GunPose g;
    {
        std::scoped_lock lock{takeGuard};
        g = gunPose;
    }
    if (g.blend < 0.01) { memories[0] = memories[1] = {}; return; }
    static const RE::BSFixedString weapon{"WEAPON"}, neck{"Neck"}, head{"HEAD"};
    const auto right = WholeArm(tree, 1), left = WholeArm(tree, -1);
    const int gun = Find(tree, weapon);
    if (!right || gun < 0) return;
    const double s = std::clamp(g.blend, 0.0, 1.0);
    const Vec up{0, 0, 1}, forward = Forward(heading);
    const auto lies = [&] {
        const Mat m = Read(tree.bone[gun].world.rotate);
        return storage.load() == 1 ? Transpose(m) : m;
    };
    const Mat before = lies();
    const Vec from = Read(tree.bone[gun].world.translate);
    const Vec barrel = Unit(Apply(before, {0, 1, 0}), forward);
    const Vec pivot = from + barrel * (g.pistol ? 5.0 : 12.0);
    const Vec lift = (g.spot - pivot) * s;
    // The muzzle is taken across them to their left, then turned as they ask.
    const Vec want = Unit(forward * std::cos(Scintilla::Inspect::kGunAcross) - Right(heading) * std::sin(Scintilla::Inspect::kGunAcross), forward);
    const Vec hinge = Unit(Cross(barrel, want), up);
    const double apart = std::atan2(Length(Cross(barrel, want)), Dot(barrel, want));
    const double way =
        Dot(Apply(AboutAxis(hinge, apart), barrel), want) >= Dot(Apply(AboutAxis(hinge, -apart), barrel), want) ? 1.0 : -1.0;
    const Mat align = AboutAxis(hinge, way * apart * s);
    const Vec aimed = Apply(align, barrel);
    const Vec across = Unit(Cross(up, aimed), Right(heading));
    const double raise = Apply(AboutAxis(across, 0.3), aimed).z < aimed.z ? -1.0 : 1.0;  // which way turns the muzzle up
    const Mat turn = Multiply(AboutAxis(across, raise * g.tip * s), Multiply(AboutAxis(aimed, g.roll * s), align));

    // The left hand is on it if it is near the length of it as the animation stands.
    std::optional<std::pair<Vec, HandWays>> other;
    if (left) {
        const Vec wrist = Place(tree, (*left)[kHand]);
        const double along = std::clamp(Dot(wrist - from, barrel), -10.0, 50.0);
        if (Length(wrist - (from + barrel * along)) < 16.0) other = {wrist, HandOf(tree, *left)};
    }

    const auto solve = [&](const std::array<int, kCount>& at, int side, Vec wrist, const HandWays& grip, ArmMemory& memory) {
        ArmAsk ask;
        ask.grip = grip;
        ask.wrist = [wrist](const HandWays&) { return wrist; };
        ask.pole = Place(tree, at[kFore]) - Place(tree, at[kUpper]);  // the elbow stays about where it is
        ask.limited = false;  // the turning is limited instead, so the hands stay on the gun
        SolveArm(tree, at, side, ask, forward, memory, nullptr);
    };
    const Vec hand = Place(tree, (*right)[kHand]);
    const HandWays held = HandOf(tree, *right);
    const bool carried = Under(tree, gun, (*right)[kHand]);
    solve(*right, 1, pivot + Apply(turn, hand - pivot) + lift, {Apply(turn, held.fingers), Apply(turn, held.palm)}, memories[1]);
    // A gun that does not hang from the hand in this skeleton is taken round alongside it.
    if (!carried) Turn(tree, weapon, turn, pivot, lift);

    const Mat moved = Multiply(lies(), Transpose(before));  // how the gun has in fact turned
    const Vec now = Read(tree.bone[gun].world.translate);
    if (other && left)
        solve(*left, -1, now + Apply(moved, other->first - from),
            {Apply(moved, other->second.fingers), Apply(moved, other->second.palm)}, memories[0]);
    // The head goes down to it.
    const Mat look = AboutAxis(Right(heading), -0.14 * s);
    Turn(tree, neck, look);
    Turn(tree, head, look);
}

// The parts of the body as they are in this skeleton now, sized as given. Nothing if a bone is missing.
std::optional<BodyShapes> Shapes(const RE::BSFlattenedBoneTree& tree, double heading, const Scintilla::Body::Sizes& sizes) {
    using namespace Scintilla::Body;
    static const RE::BSFixedString names[]{"HEAD", "Neck", "Chest", "Pelvis", "LArm_UpperArm", "LArm_ForeArm1",
        "RArm_UpperArm", "RArm_ForeArm1", "LLeg_Thigh", "LLeg_Calf", "RLeg_Thigh", "RLeg_Calf"};
    Vec at[12];
    for (int i = 0; i < 12; ++i) {
        const int bone = Find(tree, names[i]);
        if (bone < 0) return std::nullopt;
        at[i] = Read(tree.bone[bone].world.translate);
    }
    const Vec facing = Forward(heading), crown = Unit(at[0] - at[1]);
    const auto part = [&](int p, Vec a, Vec b) { return Make(a, b, facing, sizes[p]); };
    return BodyShapes{part(kHead, at[0] + crown * 2.0, at[0] + crown * 8.0), part(kNeck, at[1], at[0]),
        part(kChest, at[2], at[1]), part(kBelly, at[3], at[2]), part(kUpperArmLeft, at[4], at[5]),
        part(kUpperArmRight, at[6], at[7]), part(kThighLeft, at[8], at[9]), part(kThighRight, at[10], at[11])};
}

// The forearms, hands and shins: measured apart, so they are not taken for part of the chest or belly.
std::vector<Scintilla::Body::Limb> Limbs(const RE::BSFlattenedBoneTree& tree) {
    static const RE::BSFixedString names[][2]{{"LArm_ForeArm1", "LArm_Hand"}, {"RArm_ForeArm1", "RArm_Hand"},
        {"LArm_Hand", "LArm_Finger23"}, {"RArm_Hand", "RArm_Finger23"}, {"LLeg_Calf", "LLeg_Foot"},
        {"RLeg_Calf", "RLeg_Foot"}};
    std::vector<Scintilla::Body::Limb> out;
    for (const auto& pair : names) {
        const int a = Find(tree, pair[0]), b = Find(tree, pair[1]);
        if (a >= 0 && b >= 0) out.push_back({Read(tree.bone[a].world.translate), Read(tree.bone[b].world.translate)});
    }
    return out;
}

// Where the gun's points are now, out from the weapon bone.
std::vector<Vec> GunNow(const RE::BSFlattenedBoneTree& tree, const std::vector<Vec>& points) {
    static const RE::BSFixedString weapon{"WEAPON"};
    const int gun = Find(tree, weapon);
    std::vector<Vec> out;
    if (gun < 0) return out;
    Mat lies = Read(tree.bone[gun].world.rotate);
    if (storage.load() == 1) lies = Transpose(lies);
    const Vec at = Read(tree.bone[gun].world.translate);
    out.reserve(points.size());
    for (const auto& p : points) out.push_back(at + Apply(lies, p) * tree.bone[gun].world.scale);
    return out;
}

// Lays the free hand on the wall beside: the elbow bends to the right length, the arm points at the spot, the elbow
// drops, and the hand turns palm to the wall with the fingers up.
void ReachOut(RE::BSFlattenedBoneTree& tree, double heading, int side) {
    constexpr double kPalm = 3.5, kAhead = 12.0;  // wrist off the wall and ahead of the shoulder
    const auto& goal = reach[side < 0 ? 0 : 1];
    const double amount = goal.amount.load(), infront = goal.ahead.load();
    static ArmMemory memories[2];
    if (amount < 0.01) {
        memories[side < 0 ? 0 : 1] = {};
        return;
    }
    const double low = goal.low.load();       // crouched, the head is down by the shoulder, so the hand goes lower
    const double drop = 9.0 + 11.0 * low - 5.0 * infront;  // below the shoulder, less when bracing against a wall ahead
    std::array<RE::BSFixedString, kCount> arm;
    for (int i = 0; i < kCount; ++i) arm[i] = ArmBone(side, i);
    std::array<int, kCount> at{};
    for (int i = 0; i < kCount; ++i) at[i] = Find(tree, arm[i]);
    static bool told = false;
    bool whole = true;
    for (int i = 0; i < kCount; ++i) whole = whole && (at[i] >= 0 || i == kTwist || i == kOuterTwist);
    if (!whole || !Under(tree, at[kHand], at[kFore]) || !Under(tree, at[kFore], at[kUpper])) {
        if (!told) {
            told = true;
            std::string chain;
            for (int bone = Find(tree, arm[kHand]), steps = 0; bone >= 0 && bone < tree.boneCount && steps < 10;
                 bone = tree.bone[bone].parent, ++steps)
                chain += std::string(tree.bone[bone].name.c_str()) + " < ";
            spdlog::warn("Wall touch: arm bones not as expected ({}), leaving the arm alone", chain);
        }
        return;
    }
    static bool noted = false;  // once: how the forearm is put together on this skeleton
    if (!noted) {
        noted = true;
        std::string bones;
        for (const int i : {kHand, kOuterTwist, kTwist, kFore}) {
            const int parent = at[i] >= 0 ? tree.bone[at[i]].parent : -1;
            bones += std::string(arm[i].c_str()) + (at[i] < 0 ? " missing" : parent >= 0 && parent < tree.boneCount
                ? " under " + std::string(tree.bone[parent].name.c_str()) : " at the top") + "; ";
        }
        spdlog::info("Wall touch: {}", bones);
    }
    const auto place = [&](int i) { return Read(tree.bone[at[i]].world.translate); };
    const double s = amount * amount * (3 - 2 * amount);
    const Vec forward = Forward(heading), outward = Right(heading) * static_cast<double>(side), up{0, 0, 1};
    const Vec into = Unit({goal.east.load(), goal.north.load(), 0}, outward);
    const Vec wall{goal.x.load(), goal.y.load(), goal.z.load()};
    const Vec shoulder = place(kUpper), rest = place(kHand);
    Vec target = shoulder + forward * (kAhead - 4.0 * low) - up * drop;
    target = target + into * (Dot(wall - target, into) - kPalm);

    // Beside them the fingers lie forward and a little up; on a wall ahead they point up.
    const Vec fingers = Unit(Flat(up * (0.35 + 0.55 * infront) + forward * (0.9 - 0.45 * infront), into), up);
    ArmAsk ask;
    ask.grip = {fingers, into};
    ask.wrist = [&](const HandWays&) { return target; };
    ask.share = s;
    ask.turn = s;
    ask.pole = up * -1.0 - forward * 0.4 + outward * (0.15 + 0.25 * infront);
    ArmReport report;
    SolveArm(tree, at, side, ask, forward, memories[side < 0 ? 0 : 1], &report);
    // The fingers go the way the hand ended up, which is the way asked as far as the wrist allows.
    const HandWays want = HandOf(tree, at);

    // The fingers open out flat against the wall; how far apart they are stays as the animation has it.
    static const auto joints = [] {
        std::array<std::array<std::array<RE::BSFixedString, 3>, 4>, 2> all;
        for (int hand = 0; hand < 2; ++hand)
            for (int finger = 0; finger < 4; ++finger)
                for (int joint = 0; joint < 3; ++joint)
                    all[hand][finger][joint] = RE::BSFixedString{
                        std::format("{}Arm_Finger{}{}", hand == 0 ? 'L' : 'R', finger + 2, joint + 1).c_str()};
        return all;
    }();
    const Vec across = Unit(Cross(want.fingers, want.palm), outward);
    for (const auto& finger : joints[side < 0 ? 0 : 1]) {
        Turning last;
        for (int joint = 0; joint < 3; ++joint) {
            const int here = Find(tree, finger[joint]);
            const int next = joint < 2 ? Find(tree, finger[joint + 1]) : -1;
            if (here >= 0 && next >= 0) {
                const Vec now = Unit(Read(tree.bone[next].world.translate) - Read(tree.bone[here].world.translate));
                last = Point(now, Unit(want.fingers + across * Dot(now, across)));
            }
            // The last joint has nothing beyond it to go by, so it opens as the one before did.
            if (here >= 0) Turn(tree, finger[joint], Matrix(last, 0.85 * s));
        }
    }

    static int notes = 0;
    static int aheadNotes = 0;
    int& count = infront > 0.5 ? aheadNotes : notes;
    if (count < 6 && amount > 0.98) {
        ++count;
        spdlog::info("Wall touch: {} hand, {} wall {:.0f} from the shoulder, arm {:.0f} long, wrist {:.0f} short of "
            "its spot, asked to bend {:.0f} deg", side < 0 ? "left" : "right", infront > 0.5 ? "front" : "side",
            Dot(wall - shoulder, into), Length(place(kFore) - shoulder) + Length(place(kHand) - place(kFore)),
            Length(target - place(kHand)), report.wrist * 180 / std::numbers::pi);
    }
}

// Which way the animation has their chest, against the way they are turned: kept while in cover, for turning there,
// and written down a moment after going in.
void NoteCover(const RE::BSFlattenedBoneTree& tree, double heading) {
    bool covered = false;
    {
        std::scoped_lock lock{coverGuard};
        covered = coverAgainst.has_value();
    }
    const bool due = coverNote.load() > 0 && coverNote.fetch_sub(1) == 1;
    if (!covered && !due) {
        chestTurn = 100.0;
        return;
    }
    const int left = Find(tree, ArmBone(-1, kUpper)), right = Find(tree, ArmBone(1, kUpper));
    static const RE::BSFixedString head{"HEAD"};
    const int top = Find(tree, head);
    if (left < 0 || right < 0 || top < 0) return;
    const Vec across = Place(tree, right) - Place(tree, left);
    const double chest = std::atan2(-across.y, across.x);  // the way the shoulders face
    const double turned = std::remainder(chest - heading, 2.0 * std::numbers::pi);
    chestTurn = turned;
    if (due)
        spdlog::info("Take cover: chest turned {:.2f} from their heading, head {:.0f} above the feet", turned,
            Place(tree, top).z - feet.load());
}

void PoseTree(RE::BSFlattenedBoneTree& tree, RE::NiUpdateData& data) {
    if (!tree.bone || tree.boneCount <= 0 || tree.boneCount > 1024) return;
    changed.clear();
    changedTree = &tree;
    const double heading = bodyYaw.load();
    const double r = roll.load(), p = pitch.load(), y = lookYaw.load();
    double v = lookPitch.load();
    static const RE::BSFixedString spine1{"SPINE1"}, spine2{"SPINE2"}, neck{"Neck"}, head{"HEAD"};
    NoteStoop(tree, head);
    NoteHead(tree, head);
    if (std::abs(r) > 0.002 || std::abs(p) > 0.002) {
        // Half from each of the two lower spine bones, so the back curves rather than hinges.
        const Mat half = Multiply(AboutAxis(Forward(heading), r / 2), AboutAxis(Right(heading), -p / 2));
        Turn(tree, spine1, half);
        Turn(tree, spine2, half);
    }
    const Worn worn = WornNow();
    if (const auto bare = Shapes(tree, heading, Scintilla::Body::kBare)) NoteBare(*bare, Limbs(tree));
    NoteCover(tree, heading);
    // With a gun held to be looked over, they look at it and not where the camera has gone.
    double gunUp = 0;
    {
        std::scoped_lock lock{takeGuard};
        gunUp = std::clamp(gunPose.blend, 0.0, 1.0);
    }
    double turn = y, excess = 0, facingNow = y, animated = 0;
    if (limitHead.load())
        if (const auto facing = HeadFacing(tree, head, heading)) {
            animated = facing->turn;
            turn = HeadTurn(facing->turn, y);
            facingNow = facing->turn + turn;
            if (limitNod.load()) excess = NodExcess(facing->nod, v);
        }
    turn *= 1.0 - gunUp;
    excess *= 1.0 - gunUp;
    v *= 1.0 - gunUp;
    if (std::abs(turn) > 0.002 || std::abs(v) > 0.002 || std::abs(excess) > 0.002) {
        // `before` is how much of the turn the bones above have already given this one.
        const auto part = [&](double share, double before) {
            const Mat look = HeadAim(heading, animated + turn * before, turn * share, v * share);
            // Anything past the nod's limit is taken off about the way the head now faces, so it cannot twist it.
            return Multiply(AboutAxis(Right(heading + facingNow), -excess * share), look);
        };
        Turn(tree, neck, part(0.4, 0.0));
        Turn(tree, head, part(0.6, 0.4));
    }
    ReachOut(tree, heading, -1);
    ReachOut(tree, heading, 1);
    TakeArm(tree, heading);
    TurnGun(tree, heading);
    PressToWall(tree);
    if (shapesWanted.load())
        if (const auto after = Shapes(tree, heading, worn.sizes)) NoteShapes(*after, GunNow(tree, worn.gun));
    if (!changed.empty()) Settle(tree, data);
}

using PassFn = void (*)(RE::BSFlattenedBoneTree*, RE::NiUpdateData&, std::uint32_t);
PassFn passes[3]{};

template <std::size_t Slot>
void Pass(RE::BSFlattenedBoneTree* tree, RE::NiUpdateData& data, std::uint32_t flags) {
    // One pass may call another: only the outermost poses.
    const bool mine = tree && depth == 0 && PlayerTree(*tree);
    if (mine) {
        std::scoped_lock lock{guard};
        Restore(*tree);
    }
    ++depth;
    passes[Slot](tree, data, flags);
    --depth;
    if (mine) {
        std::scoped_lock lock{guard};
        Guard([&] { PoseTree(*tree, data); });
    }
}

// What is in the way between two places given from the character's feet: so far ahead, so far right, so high.
std::optional<double> Feel(RE::PlayerCharacter& player, double heading, Vec start, Vec way) {
    const auto& at = player.data.location;
    const Vec from = Vec{at.x, at.y, at.z + start.z} + Forward(heading) * start.y + Right(heading) * start.x;
    const Vec to = from + (Forward(heading) * way.y + Right(heading) * way.x) * kFeelLength;
    const auto point = [](Vec v) {
        return RE::NiPoint3{static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
    };
    return SurfaceBeside(player, point(from), point(to));
}

std::optional<Wall> WallBeside(RE::PlayerCharacter& player, double heading, int side, double lower) {
    const Vec out{static_cast<double>(side), 0, 0};
    const auto back = Feel(player, heading, {0, kFeelBack, kFeelHigh - lower}, out);
    if (!back) return std::nullopt;
    return FindWall(back, Feel(player, heading, {0, kFeelFront, kFeelHigh - lower}, out),
        Feel(player, heading, {0, (kFeelBack + kFeelFront) / 2, kFeelLow - lower}, out));
}

std::optional<Wall> WallAhead(RE::PlayerCharacter& player, double heading, double lower, bool touching) {
    constexpr Vec forward{0, 1, 0};
    const auto left = Feel(player, heading, {-kShoulder, 0, kFeelHigh - lower}, forward);
    if (!left) return std::nullopt;
    return FindWallAhead(left, Feel(player, heading, {kShoulder, 0, kFeelHigh - lower}, forward),
        Feel(player, heading, {0, 0, kFeelLow - lower}, forward), touching);
}

bool OnGround(RE::PlayerCharacter& player) {
    const auto state = player.DoGetCharacterState();
    return state != RE::IMovementState::CHARACTER_STATE::kJumping && state != RE::IMovementState::CHARACTER_STATE::kInAir;
}

// Empty hands, on foot or crouched, on the ground: whether there is a wall for them.
void TouchStep(RE::PlayerCharacter& player, double dt, bool able, double speed) {
    constexpr std::uint32_t kSprinting = 0x100;
    const bool empty = able && !player.GetWeaponMagicDrawn() && OnGround(player);
    const bool free = empty && touchWanted && speed < 420 && (player.moveMode & kSprinting) == 0;
    recentSpeed = RecentSpeed(recentSpeed, speed, dt);
    const bool rushing = empty && braceWanted && recentSpeed > kBraceSpeed;
    // Once braced, the hands stay while the wall is there: always with wall touching on, else just for a moment.
    const bool reaching = free || rushing || (empty && press.on && (touchWanted || press.hurry > 0));
    const double heading = player.data.angle.z;
    const double lower = player.IsSneaking() ? kFeelCrouch : 0.0;
    std::optional<Wall> left, right, ahead;
    if (reaching) ahead = WallAhead(player, heading, lower, press.on || rushing);
    if (free) {
        left = WallBeside(player, heading, -1, lower);
        right = WallBeside(player, heading, 1, lower);
    }
    press.Step(dt, reaching, ahead, rushing);
    // A wall ahead takes both hands, so the one beside is let go of; so does leaning on it.
    touch.Step(dt, free && !press.on, left, right);

    static double crouched = 0;  // eases, so the hand does not jump as he drops
    crouched = Approach(crouched, player.IsSneaking() ? 1.0 : 0.0, 6.0, dt);
    const Vec forward = Forward(heading), across = Right(heading);
    const auto& at = player.data.location;
    const double height = at.z + kFeelHigh - lower;
    for (int i = 0; i < 2; ++i) {
        const int side = i == 0 ? -1 : 1;
        HandAt beside, infront;
        if (touch.side == side) {
            const Vec outward = across * static_cast<double>(side);
            beside = {touch.amount,
                Vec{at.x, at.y, height} + forward * ((kFeelBack + kFeelFront) / 2) + outward * touch.wall.distance,
                Unit(outward - forward * touch.wall.slant)};
        }
        if (press.on)
            infront = {press.amount,
                Vec{at.x, at.y, height} + across * (side * kShoulder) +
                    forward * (press.wall.distance + press.wall.slant * side * kShoulder),
                Unit(forward - across * press.wall.slant)};
        const HandAt hand = Blend(beside, infront);
        auto& out = reach[i];
        out.x = static_cast<float>(hand.point.x);
        out.y = static_cast<float>(hand.point.y);
        out.z = static_cast<float>(hand.point.z);
        out.east = static_cast<float>(hand.into.x);
        out.north = static_cast<float>(hand.into.y);
        out.ahead = static_cast<float>(hand.ahead);
        out.low = static_cast<float>(crouched);
        out.amount = static_cast<float>(hand.amount);
    }
}

}

void ConfigurePose(bool leanOn, int headTracking, bool wallTouch, bool slopeLean, bool wallBrace) {
    slopeWanted = slopeLean;
    braceWanted = wallBrace;
    touchWanted = wallTouch;
    leanWanted = leanOn;
    headMode = headTracking;
}

void ConfigureBody(bool show) { shapesWanted = show; }

void NoteCoverPose() { coverNote = 90; }
std::pair<float, float> CoverPress() {
    if (!playerModel.load()) return {0.0F, 0.0F};
    return {pressX.load(), pressY.load()};
}

std::optional<double> CoverChest() {
    const double turned = chestTurn.load();
    if (turned > 10.0) return std::nullopt;
    return turned;
}

bool RotationsTransposed() { return storage.load() == 1; }

ArmReport TakeArmReport() {
    std::scoped_lock lock{takeGuard};
    return std::exchange(armReport, {});
}

void SetTakePose(const TakePose& pose) {
    std::scoped_lock lock{takeGuard};
    taking = pose;
    if (pose.arm <= 0) takingHand.known = false;
}

void SetGunPose(const GunPose& pose) {
    std::scoped_lock lock{takeGuard};
    gunPose = pose;
}


HandSpot TakingHand() {
    std::scoped_lock lock{takeGuard};
    return takingHand;
}

void InstallPose() {
    if (installed) return;
    installed = true;
    // Another head tracking plugin would turn the same bones.
    if (GetModuleHandleW(L"SmoothHeadtracking.dll")) {
        spdlog::warn("Pose: Smooth Headtracking is installed, leaving the head to it");
        headMode = 0;
    }
    REL::Relocation<std::uintptr_t> table{ RE::VTABLE::BSFlattenedBoneTree[0] };
    const auto* slots = reinterpret_cast<const PassFn*>(table.address());
    for (std::size_t i = 0; i < 3; ++i) passes[i] = slots[0x30 + i];
    table.write_vfunc(0x30, &Pass<0>);
    table.write_vfunc(0x31, &Pass<1>);
    table.write_vfunc(0x32, &Pass<2>);
    spdlog::info("Pose: ready");
}

void PoseStep(RE::PlayerCharacter& player, float delta, bool menu) {
    if (!installed || menu) return;
    const double dt = std::clamp<double>(delta, 0.0, 0.1);
    auto* camera = RE::PlayerCamera::GetSingleton();
    const auto* view = RE::Main::WorldRootCamera();
    const bool third = camera && view && camera->currentState &&
        camera->currentState->id.get() == RE::CameraStates::k3rdPerson;
    const bool able = third && player.lifeState == 0 && player.knockState == 0 && !player.inSyncAnim &&
        player.interactingState == static_cast<RE::INTERACTING_STATE>(0) && !player.IsSwimming() &&
        !RE::PowerArmor::ActorInPowerArmor(player) && !RE::IsPlayerInDialogue();
    playerModel = able ? player.Get3D() : nullptr;
    // The cover animation has the chest turned well round from the way they are turned, and coming out of it takes a
    // moment: held to the heading meanwhile, the head is wrung round on the neck. So it is left be until that is done.
    static double settling = 0;
    const bool inCover = InCover() && !CoverPeeking();
    settling = inCover ? kHeadSettle : std::max(0.0, settling - dt);
    const bool covered = inCover || settling > 0;  // the cover animation's head and hands are left as they are
    {
        auto against = able ? CoverWall() : std::nullopt;
        std::scoped_lock lock{coverGuard};
        coverAgainst = against;
    }
    const bool stance = !Inspecting() &&
        HeadLeftToStance(player.weaponState == RE::WEAPON_STATE::kDrawn, player.IsSneaking());
    limitHead = (headMode != 0 || Inspecting()) && !covered;
    limitNod = limitHead.load() && !FacingForAction() && !stance;  // aiming poses the head itself
    const double yaw = player.data.angle.z;
    const auto& place = player.data.location;
    const double moved = std::hypot(place.x - lastPlace.x, place.y - lastPlace.y);
    Lean wantLean;
    Look wantLook;
    if (able && have && dt > 0 && moved < 200) {  // further than that is a teleport or a load
        const double speed = moved / dt;
        const double turnRate = std::remainder(yaw - lastYaw, 2.0 * std::numbers::pi) / dt;
        smoothedAcceleration = Approach(smoothedAcceleration, (speed - lastSpeed) / dt, 8.0, dt);
        lastSpeed = speed;
        if (leanWanted && (MovingFreely() || FeelOnFoot())) {
            wantLean = WantedLean(speed, turnRate, smoothedAcceleration);
            wantLean.roll *= MovementLean();
            wantLean.pitch *= MovementLean();
        }
        // Weapon out or away, but not crouched (already bent) or aiming.
        const bool footing = speed > 40 && OnGround(player);
        grade = Approach(grade, footing ? std::clamp((place.z - lastPlace.z) / moved, -1.2, 1.2) : 0.0, 4.0, dt);
        if (slopeWanted && !player.IsSneaking() && !FacingForAction()) wantLean.pitch += SlopeLean(grade, speed);
        // Not while facing the camera to shoot: the game is already aiming the body there.
        if ((headMode != 0 || Inspecting()) && !FacingForAction() && !covered && !stance) {
            // Someone talking comes first, then what the prompt names, then (if curious) something passed by.
            std::optional<RE::NiPoint3> at;
            if (const auto item = InspectCamera()) at = RE::NiPoint3{item->x, item->y, item->z};  // what is in hand
            if (!at) at = TalkerPoint(player, delta);
            if (!at) at = SelectedPoint(player);
            if (!at && headMode == 2) at = InterestPoint(player, delta);
            if (at) {
                const double dx = at->x - place.x, dy = at->y - place.y;
                const double eye = player.IsSneaking() ? 70.0 : 110.0;
                const double down = std::atan2(place.z + eye - at->z, std::max(1.0, std::hypot(dx, dy)));
                // Underfoot, the way to it swings about with every step: they only look down.
                const double way = std::hypot(dx, dy) < kUnderfoot ? yaw : std::atan2(dx, dy);
                wantLook = WantedLook(headHold, yaw, way, down);
            } else {
                const auto& m = view->worldToCam;
                const double x = m[0][0], y = m[0][1];
                const double heading = std::atan2(-y, x);
                const double down = -std::atan2(m[3][2], std::hypot(m[3][0], m[3][1]));
                if (std::isfinite(heading) && std::hypot(x, y) > 1e-5) wantLook = WantedLook(headHold, yaw, heading, down);
            }
            // Reaching has already tipped the whole back: only a small nod on top of it.
            if (Grabbing() && !Inspecting()) wantLook.pitch = std::min(wantLook.pitch, 0.2);
        }
    } else {
        lastSpeed = 0;
        smoothedAcceleration = 0;
        grade = 0;
    }
    BodyStep(player, dt, able && have && lastSpeed < 10);
    TouchStep(player, dt, able && have && !Grabbing() && !covered, lastSpeed);
    lastYaw = yaw;
    lastPlace = place;
    have = true;

    lean.roll = Approach(lean.roll, wantLean.roll, 5.0, dt);
    lean.pitch = Approach(lean.pitch, wantLean.pitch, 5.0, dt);
    look.yaw = Approach(look.yaw, wantLook.yaw, 8.0, dt);
    look.pitch = Approach(look.pitch, wantLook.pitch, 8.0, dt);
    bodyYaw = static_cast<float>(yaw);
    feet = static_cast<float>(place.z);
    placeX = place.x;
    placeY = place.y;
    upright = able && !player.IsSneaking() && !FacingForAction();
    itemNamed = SelectedPoint(player).has_value();
    roll = static_cast<float>(lean.roll);
    pitch = static_cast<float>(lean.pitch);
    lookYaw = static_cast<float>(look.yaw);
    lookPitch = static_cast<float>(look.pitch);
}

void ResetPose() {
    ResetBody();
    SetGunPose({});
    playerModel = nullptr;
    pressX = pressY = 0;
    std::scoped_lock lock{guard};
    changed.clear();
    changedTree = nullptr;
    lean = {};
    look = {};
    touch = {};
    press = {};
    coverNote = 0;
    {
        std::scoped_lock lock{coverGuard};
        coverAgainst.reset();
    }
    headHold = {};
    for (auto& hand : reach) hand.amount = 0;
    grade = recentSpeed = 0;
    have = false;
}
}
