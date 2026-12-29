#include "PluginState.h"
#include "Pose.h"
#include "Movement.h"
#include "Select.h"
#include "Cover.h"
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
std::atomic<bool> limitHead{false}, limitNod{false};
std::atomic<float> rise{0};      // how far from the crouch to standing the hips and legs are drawn, 0 to 1
std::atomic<float> risen{0};     // the height that added
std::atomic<float> feet{0};        // the height of the ground under the character
std::atomic<int> standing{-1};   // how good a standing pose this moment would be to remember; -1 for none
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

// Rising out of a crouch is drawn by taking the hips and legs towards how they were last seen standing. The arms,
// gun and head hang from them as animated, so they stay as they were.
constexpr int kRisers = 8;
const char* const kRiserNames[kRisers]{"COM", "Pelvis", "LLeg_Thigh", "LLeg_Calf", "LLeg_Foot", "RLeg_Thigh",
    "RLeg_Calf", "RLeg_Foot"};
struct Rel { Mat turn; Vec at; };  // a bone as it sits on its parent
struct Stance { Rel bone[kRisers]; int quality = -1; double height = 0; } upright;  // height: the hips above the feet

// A bone's rotation as one that carries its own directions into the world.
Mat Into(const RE::NiTransform& world, bool transposed) {
    const Mat m = Read(world.rotate);
    return transposed ? Transpose(m) : m;
}

Rel Relative(const RE::BSFlattenedBoneTree& tree, int bone, bool transposed) {
    const auto& above = tree.bone[tree.bone[bone].parent].world;
    const auto& own = tree.bone[bone].world;
    const Mat back = Transpose(Into(above, transposed));
    const double scale = above.scale > 0 ? above.scale : 1.0;
    return {Multiply(back, Into(own, transposed)),
        Apply(back, Read(own.translate) - Read(above.translate)) * (1.0 / scale)};
}

// Which way round stored rotations go, and where the named bones are. False if the skeleton is not as expected.
bool Frame(const RE::BSFlattenedBoneTree& tree, int (&index)[kRisers], bool& transposed) {
    static const RE::BSFixedString names[kRisers]{kRiserNames[0], kRiserNames[1], kRiserNames[2], kRiserNames[3],
        kRiserNames[4], kRiserNames[5], kRiserNames[6], kRiserNames[7]};
    for (int k = 0; k < kRisers; ++k) {
        index[k] = -1;
        for (int i = 0; i < tree.boneCount; ++i)
            if (tree.bone[i].name == names[k]) { index[k] = i; break; }
        const int parent = index[k] < 0 ? -1 : tree.bone[index[k]].parent;
        if (parent < 0 || parent >= tree.boneCount) {
            static bool told = false;
            if (!told) spdlog::warn("Pose: no {} bone, cannot rise out of the crouch", kRiserNames[k]);
            told = true;
            return false;
        }
    }
    const auto& leg = tree.bone[index[3]];
    const auto& above = tree.bone[leg.parent].world;
    transposed = Transposed(Read(above.rotate), Read(above.translate), above.scale, Read(leg.local.translate),
        Read(leg.world.translate));
    return true;
}

void Remember(const RE::BSFlattenedBoneTree& tree, int quality) {
    int index[kRisers];
    bool transposed = false;
    if (!Frame(tree, index, transposed)) return;
    // A pose with lower hips than one already seen is not standing, however still it is. Much higher hips always win.
    const double height = tree.bone[index[0]].world.translate.z - feet.load();
    const bool taller = height > upright.height + 8.0;
    if (upright.quality >= 0 && !taller && (quality < upright.quality || height < upright.height - 3.0)) return;
    for (int k = 0; k < kRisers; ++k) upright.bone[k] = Relative(tree, index[k], transposed);
    if (quality > upright.quality || taller)
        spdlog::info("Pose: standing pose learnt (quality {}, hips {:.0f} up)", quality, height);
    upright.quality = quality;
    upright.height = height;
}

// Returns how far up the hips went.
double Rise(RE::BSFlattenedBoneTree& tree, double share) {
    int index[kRisers];
    bool transposed = false;
    if (upright.quality < 0 || !Frame(tree, index, transposed)) return 0;
    const int root = index[0];
    const int count = tree.boneCount;
    // Where each bone under the hips sits on its parent, as animated, with the named ones taken towards standing.
    std::vector<int> under;
    std::vector<Rel> rel;
    for (int i = 0; i < count; ++i) {
        const int parent = tree.bone[i].parent;
        if (parent < 0 || parent >= count || !Under(tree, i, root)) continue;
        Rel r = Relative(tree, i, transposed);
        for (int k = 0; k < kRisers; ++k)
            if (index[k] == i) {
                r.turn = Blend(r.turn, upright.bone[k].turn, share);
                r.at = r.at + (upright.bone[k].at - r.at) * share;
            }
        under.push_back(i);
        rel.push_back(r);
    }
    const float was = tree.bone[root].world.translate.z;
    // Put together again from the top down: a parent before its children, however the array is ordered.
    std::vector<char> done(static_cast<std::size_t>(count), 1);
    for (const int i : under) done[i] = 0;
    for (bool moved = true; moved;) {
        moved = false;
        for (std::size_t n = 0; n < under.size(); ++n) {
            const int i = under[n];
            const int parent = tree.bone[i].parent;
            if (done[i] || !done[parent]) continue;
            const auto& above = tree.bone[parent].world;
            const Mat frame = Into(above, transposed);
            auto& world = tree.bone[i].world;
            const RE::NiTransform before = world;
            const Mat turn = Multiply(frame, rel[n].turn);
            const Vec at = Read(above.translate) + Apply(frame, rel[n].at) * (above.scale > 0 ? above.scale : 1.0);
            Write(transposed ? Transpose(turn) : turn, world.rotate);
            world.translate = {static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z)};
            changed.push_back({i, before, world});
            done[i] = 1;
            moved = true;
        }
    }
    return std::clamp<double>(tree.bone[root].world.translate.z - was, 0.0, 80.0);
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

void PoseTree(RE::BSFlattenedBoneTree& tree, RE::NiUpdateData& data) {
    if (!tree.bone || tree.boneCount <= 0 || tree.boneCount > 1024) return;
    changed.clear();
    changedTree = &tree;
    const double heading = bodyYaw.load();
    const double r = roll.load(), p = pitch.load(), y = lookYaw.load(), v = lookPitch.load();
    static const RE::BSFixedString spine1{"SPINE1"}, spine2{"SPINE2"}, neck{"Neck"}, head{"HEAD"};
    if (std::abs(r) > 0.002 || std::abs(p) > 0.002) {
        // Half from each of the two lower spine bones, so the back curves rather than hinges.
        const Mat half = Multiply(AboutAxis(Forward(heading), r / 2), AboutAxis(Right(heading), -p / 2));
        Turn(tree, spine1, half);
        Turn(tree, spine2, half);
    }
    const double share = rise.load();
    if (const int quality = standing.load(); quality >= 0) Remember(tree, quality);
    risen = static_cast<float>(share > 0.005 ? Rise(tree, std::min(share, 1.0)) : 0.0);
    // Once per push of the stick, what rising had to work with and what came of it.
    static bool reported = false;
    static int reports = 0;
    if (share < 0.05) reported = false;
    else if (share > 0.9 && !reported && reports < 30) {
        reported = true;
        ++reports;
        spdlog::info("Pose: rising, standing pose quality {} (hips {:.0f} up), hips lifted {:.0f}", upright.quality,
            upright.height, static_cast<double>(risen.load()));
    }
    double turn = y, excess = 0, facingNow = y;
    if (limitHead.load())
        if (const auto facing = HeadFacing(tree, head, heading)) {
            turn = HeadTurn(facing->turn, y);
            facingNow = facing->turn + turn;
            if (limitNod.load()) excess = NodExcess(facing->nod, v);
        }
    if (std::abs(turn) > 0.002 || std::abs(v) > 0.002 || std::abs(excess) > 0.002) {
        const auto part = [&](double share) {
            const Mat look = Multiply(AboutAxis({0, 0, 1}, -turn * share), AboutAxis(Right(heading), -v * share));
            // Anything past the nod's limit is taken off about the way the head now faces, so it cannot twist it.
            return Multiply(AboutAxis(Right(heading + facingNow), -excess * share), look);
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
    limitHead = headMode != 0;
    limitNod = headMode != 0 && !FacingForAction();  // aiming poses the head itself
    rise = static_cast<float>(CurrentLean().rise);
    const double yaw = player.data.angle.z;
    const auto& place = player.data.location;
    const double moved = std::hypot(place.x - lastPlace.x, place.y - lastPlace.y);
    feet = place.z;
    // The game says "not crouched" as soon as the button is pressed, before the body has got up.
    static double upFor = 0;
    upFor = player.IsSneaking() ? 0.0 : upFor + dt;
    {
        // Aiming while standing still is the best pose to remember, then weapon out, then any standing still.
        const bool still = able && have && moved < 0.5 && upFor > 0.8 && CurrentLean().rise == 0;
        standing = !still ? -1 : FacingForAction() ? 2 : player.GetWeaponMagicDrawn() ? 1 : 0;
    }

    if (!able) risen = 0;
    Lean wantLean;
    Look wantLook;
    if (able && have && dt > 0 && moved < 200) {  // further than that is a teleport or a load
        const double speed = moved / dt;
        const double turnRate = std::remainder(yaw - lastYaw, 2.0 * std::numbers::pi) / dt;
        smoothedAcceleration = Approach(smoothedAcceleration, (speed - lastSpeed) / dt, 8.0, dt);
        lastSpeed = speed;
        if (leanWanted && MovingFreely()) wantLean = WantedLean(speed, turnRate, smoothedAcceleration);
        // Not while facing the camera to shoot: the game is already aiming the body there.
        if (headMode != 0 && !FacingForAction()) {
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

double RiseHeight() { return risen.load(); }

void ResetPose() {
    playerModel = nullptr;
    std::scoped_lock lock{guard};
    changed.clear();
    changedTree = nullptr;
    lean = {};
    look = {};
    have = false;
    rise = 0;
    risen = 0;
    standing = -1;
}
}
