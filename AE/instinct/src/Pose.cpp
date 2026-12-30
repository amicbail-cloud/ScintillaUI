#include "PluginState.h"
#include "Pose.h"
#include "Movement.h"
#include "Select.h"
#include "TakeCover.h"
#include "PoseCore.h"

// The character's skeleton is one flat array of bones, rebuilt from the animation on every update pass. After a pass,
// the chosen bone and everything hanging off it are turned about that bone; before the next, they are put back.
// Hooking the passes follows Fusion Framework's BoneTree (github.com/wushen233/fusion-framework-fo4, GPL-3.0).
namespace Scintilla::Plugin {
namespace {
using namespace Scintilla::Pose;

bool leanWanted = true, installed = false;
int headMode = 1;

// Written on the main thread, read by whichever thread updates the skeleton.
std::atomic<const RE::NiAVObject*> playerModel{nullptr};
std::atomic<bool> limitHead{false}, limitNod{false}, inCover{false}, torsoKnown{false};
std::atomic<float> torsoYaw{0}, torsoAhead{0}, torsoAcross{0};
std::atomic<float> bodyYaw{0}, roll{0}, pitch{0}, lookYaw{0}, lookPitch{0};

// Main thread only.
Lean lean;
Look look;
double lastYaw = 0, lastSpeed = 0, smoothedAcceleration = 0;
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

// Turns a bone, and all that hangs from it, about the bone's own place.
void Turn(RE::BSFlattenedBoneTree& tree, const RE::BSFixedString& name, const Mat& turn) {
    int root = -1;
    for (int i = 0; i < tree.boneCount; ++i)
        if (tree.bone[i].name == name) { root = i; break; }
    if (root < 0) return;
    const int parent = tree.bone[root].parent;
    if (parent < 0 || parent >= tree.boneCount) return;
    const auto& above = tree.bone[parent].world;
    const bool transposed = Transposed(Read(above.rotate), Read(above.translate), above.scale,
        Read(tree.bone[root].local.translate), Read(tree.bone[root].world.translate));
    const Vec pivot = Read(tree.bone[root].world.translate);
    for (int i = 0; i < tree.boneCount; ++i) {
        if (!Under(tree, i, root)) continue;
        auto& world = tree.bone[i].world;
        const RE::NiTransform was = world;
        const Vec at = pivot + Apply(turn, Read(world.translate) - pivot);
        Write(Turned(Read(world.rotate), turn, transposed), world.rotate);
        world.translate = {static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z)};
        changed.push_back({i, was, world});
    }
}

// How far the head is turned from the body as it stands. Which of the bone's own axes is its face is learnt from
// play: over many updates it is the one that points the way the body does.
struct Facing { double turn = 0, nod = 0; };
std::optional<Facing> HeadFacing(const RE::BSFlattenedBoneTree& tree, const RE::BSFixedString& name, double heading,
    bool learn) {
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
    if (learn && seen < 600) {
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

// Which way the shoulders face, taken as the animation left them.
void MeasureTorso(const RE::BSFlattenedBoneTree& tree, double heading) {
    static const RE::BSFixedString left{"LArm_UpperArm"}, right{"RArm_UpperArm"}, spine{"SPINE2"};
    const int l = Find(tree, left), r = Find(tree, right), s = Find(tree, spine);
    const auto* model = playerModel.load();
    if (l < 0 || r < 0 || s < 0 || !model) {
        static bool said = false;
        if (!said) spdlog::warn("Pose: shoulder bones not found ({} {} {})", l, r, s);
        said = true;
        return;
    }
    const Vec across = Read(tree.bone[r].world.translate) - Read(tree.bone[l].world.translate);
    if (std::hypot(across.x, across.y) < 1.0) return;
    const Vec from = Read(tree.bone[s].world.translate) - Read(model->world.translate);
    const Vec ahead = Forward(heading), side = Right(heading);
    torsoYaw = static_cast<float>(std::remainder(std::atan2(-across.y, across.x) - heading, 2.0 * std::numbers::pi));
    torsoAhead = static_cast<float>(from.x * ahead.x + from.y * ahead.y);
    torsoAcross = static_cast<float>(from.x * side.x + from.y * side.y);
    torsoKnown = true;
}

void PoseTree(RE::BSFlattenedBoneTree& tree, RE::NiUpdateData& data) {
    if (!tree.bone || tree.boneCount <= 0 || tree.boneCount > 1024) return;
    changed.clear();
    changedTree = &tree;
    const double heading = bodyYaw.load();
    MeasureTorso(tree, heading);
    // In cover the head's limit goes by the chest, which the animation may have turned well away from the heading.
    const bool cover = inCover.load();
    const double chest = cover && torsoKnown.load() ? heading + torsoYaw.load() : heading;
    const double r = roll.load(), p = pitch.load(), y = lookYaw.load(), v = lookPitch.load();
    static const RE::BSFixedString spine1{"SPINE1"}, spine2{"SPINE2"}, neck{"Neck"}, head{"HEAD"};
    if (std::abs(r) > 0.002 || std::abs(p) > 0.002) {
        // Half from each of the two lower spine bones, so the back curves rather than hinges.
        const Mat half = Multiply(AboutAxis(Forward(heading), r / 2), AboutAxis(Right(heading), -p / 2));
        Turn(tree, spine1, half);
        Turn(tree, spine2, half);
    }
    double turn = y, excess = 0, facingNow = y;
    if (limitHead.load())
        if (const auto facing = HeadFacing(tree, head, chest, !cover)) {
            turn = HeadTurn(facing->turn, y);
            facingNow = facing->turn + turn;
            if (limitNod.load()) excess = NodExcess(facing->nod, v);
        }
    if (std::abs(turn) > 0.002 || std::abs(v) > 0.002 || std::abs(excess) > 0.002) {
        const auto part = [&](double share) {
            const Mat look = Multiply(AboutAxis({0, 0, 1}, -turn * share), AboutAxis(Right(chest), -v * share));
            // Anything past the nod's limit is taken off about the way the head now faces, so it cannot twist it.
            return Multiply(AboutAxis(Right(chest + facingNow), -excess * share), look);
        };
        Turn(tree, neck, part(0.4));
        Turn(tree, head, part(0.6));
    }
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

}

void ConfigurePose(bool leanOn, int headTracking) {
    leanWanted = leanOn;
    headMode = headTracking;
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
    const bool pinned = CoverPinned();
    inCover = pinned;
    if (!able) torsoKnown = false;
    limitHead = headMode != 0 || pinned;
    limitNod = headMode != 0 && !FacingForAction();  // aiming poses the head itself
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
        if (leanWanted && MovingFreely()) wantLean = WantedLean(speed, turnRate, smoothedAcceleration);
        // Not while facing the camera to shoot: the game is already aiming the body there.
        if (pinned) {
            // They look along the wall, the way they are facing.
            wantLean = {};
            wantLook = {CoverSide() * kHeadYaw, 0};
        } else if (headMode != 0 && !FacingForAction()) {
            // Someone talking comes first, then what the prompt names, then (if curious) something passed by.
            auto at = TalkerPoint(player, delta);
            if (!at) at = SelectedPoint(player);
            if (!at && headMode == 2) at = InterestPoint(player, delta);
            if (at) {
                const double dx = at->x - place.x, dy = at->y - place.y;
                const double down = std::atan2(place.z + 110.0 - at->z, std::max(1.0, std::hypot(dx, dy)));
                wantLook = WantedLook(yaw, std::atan2(dx, dy), down);
            } else {
                const auto& m = view->worldToCam;
                const double x = m[0][0], y = m[0][1];
                const double heading = std::atan2(-y, x);
                const double down = -std::atan2(m[3][2], std::hypot(m[3][0], m[3][1]));
                if (std::isfinite(heading) && std::hypot(x, y) > 1e-5) wantLook = WantedLook(yaw, heading, down);
            }
        }
    } else {
        lastSpeed = 0;
        smoothedAcceleration = 0;
    }
    lastYaw = yaw;
    lastPlace = place;
    have = true;

    lean.roll = Approach(lean.roll, wantLean.roll, 5.0, dt);
    lean.pitch = Approach(lean.pitch, wantLean.pitch, 5.0, dt);
    look.yaw = Approach(look.yaw, wantLook.yaw, 8.0, dt);
    look.pitch = Approach(look.pitch, wantLook.pitch, 8.0, dt);
    bodyYaw = static_cast<float>(yaw);
    roll = static_cast<float>(lean.roll);
    pitch = static_cast<float>(lean.pitch);
    lookYaw = static_cast<float>(look.yaw);
    lookPitch = static_cast<float>(look.pitch);
}

std::optional<Torso> PlayerTorso() {
    if (!torsoKnown.load()) return std::nullopt;
    return Torso{torsoYaw.load(), torsoAhead.load(), torsoAcross.load()};
}

void ResetPose() {
    playerModel = nullptr;
    inCover = false;
    torsoKnown = false;
    std::scoped_lock lock{guard};
    changed.clear();
    changedTree = nullptr;
    lean = {};
    look = {};
    have = false;
}
}
