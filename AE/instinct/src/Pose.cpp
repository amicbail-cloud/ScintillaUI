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
std::atomic<float> duck{0};       // how much of the crouch is still drawn over a character the game has standing
std::atomic<float> dropped{0};    // how far that lowered the hips, negative
std::atomic<bool> learn{false};   // this moment's pose is a settled crouch, worth remembering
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

// Standing up to look over is the game's own stand, drawn only as far as the stick asks: the hips, legs and back are
// held towards how they were in the crouch just before. The arms, gun and head hang from them as animated.
constexpr int kRisers = 11;
constexpr int kLegs = 2, kNeeded = 8;  // the legs are needed; the rest are used if the skeleton has them
const char* const kRiserNames[kRisers]{"COM", "Pelvis", "LLeg_Thigh", "LLeg_Calf", "LLeg_Foot", "RLeg_Thigh",
    "RLeg_Calf", "RLeg_Foot", "SPINE1", "SPINE2", "Chest"};
struct Rel { Mat turn; Vec at; };  // a bone as it sits on its parent
struct Stance { Rel bone[kRisers]; bool has[kRisers]{}; bool known = false; } crouch;

// A bone's rotation as one that carries its own directions into the world.
Mat Into(const RE::NiTransform& world, bool transposed) {
    const Mat m = Read(world.rotate);
    return transposed ? Transpose(m) : m;
}

// How a bone sits on another.
Rel Relative(const RE::NiTransform& above, const RE::NiTransform& own, bool transposed) {
    const Mat back = Transpose(Into(above, transposed));
    const double scale = above.scale > 0 ? above.scale : 1.0;
    return {Multiply(back, Into(own, transposed)),
        Apply(back, Read(own.translate) - Read(above.translate)) * (1.0 / scale)};
}

// The skeleton's layout, once, for when a bone is not where it was expected.
void Describe(const RE::BSFlattenedBoneTree& tree) {
    static bool told = false;
    if (told) return;
    told = true;
    std::string line;
    for (int i = 0; i < tree.boneCount && i < 120; ++i) {
        const char* name = tree.bone[i].name.c_str();
        line += std::format("{}:{}<{} ", i, name ? name : "?", tree.bone[i].parent);
        if (line.size() > 700) {
            spdlog::info("Pose: bones {}", line);
            line.clear();
        }
    }
    const char* root = tree.name.c_str();
    spdlog::info("Pose: bones {}(tree '{}', {} bones)", line, root ? root : "?", tree.boneCount);
}

// While the stand is being drawn, the game works the drawn gun's place out again, after the skeleton is posed, from
// the standing hand, and leaves it floating there. So where the posed hand holds it is kept here, and put back each
// time the gun's node is worked out. None is set the rest of the time.
std::atomic<const RE::NiAVObject*> heldGun{nullptr};
std::mutex gunGuard;  // its own: posing updates nodes while it holds the other
Rel gunOnBody;        // the gun as the posed bone had it, on the character
bool gunTransposed = false;
std::atomic<int> gunUpdates{0};

void PutGun(RE::NiAVObject& gun) {
    const auto* model = playerModel.load();
    if (!model) return;
    Rel held;
    bool transposed;
    {
        std::scoped_lock lock{gunGuard};
        held = gunOnBody;
        transposed = gunTransposed;
    }
    const auto& body = model->world;
    const Mat frame = transposed ? Transpose(Read(body.rotate)) : Read(body.rotate);
    const Mat turn = Multiply(frame, held.turn);
    const Vec at = Read(body.translate) + Apply(frame, held.at) * (body.scale > 0 ? body.scale : 1.0);
    const double off = Length(Read(gun.world.translate) - at);
    Write(transposed ? Transpose(turn) : turn, gun.world.rotate);
    gun.world.translate = {static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z)};
    ++gunUpdates;
    static std::atomic<int> told{0};
    if (off > 1.0 && told.fetch_add(1) < 12)
        spdlog::info("Pose: gun worked out {:.0f} from the posed hand, put back", off);
}

using WorldFn = void (*)(RE::NiAVObject*, RE::NiUpdateData*);
WorldFn worlds[2]{};

template <std::size_t Slot>
void World(RE::NiAVObject* node, RE::NiUpdateData* data) {
    worlds[Slot](node, data);
    if (node && node == heldGun.load(std::memory_order_relaxed)) Guard([&] { PutGun(*node); });
}

// Which way round stored rotations go, and where the named bones are. A top bone is one with no other named bone above
// it: it is held against the whole character, so the height is kept whatever the skeleton hangs it from. False if the
// legs are not there.
struct Layout { int index[kRisers]; bool top[kRisers]; bool transposed; };
bool Frame(const RE::BSFlattenedBoneTree& tree, Layout& out) {
    static const RE::BSFixedString names[kRisers]{kRiserNames[0], kRiserNames[1], kRiserNames[2], kRiserNames[3],
        kRiserNames[4], kRiserNames[5], kRiserNames[6], kRiserNames[7], kRiserNames[8], kRiserNames[9],
        kRiserNames[10]};
    Describe(tree);
    for (int k = 0; k < kRisers; ++k) {
        out.index[k] = Find(tree, names[k]);
        if (out.index[k] < 0 && k >= kLegs && k < kNeeded) {
            static bool told = false;
            if (!told) spdlog::warn("Pose: no {} bone, cannot draw the stand gradually", kRiserNames[k]);
            told = true;
            return false;
        }
    }
    for (int k = 0; k < kRisers; ++k) {
        out.top[k] = out.index[k] >= 0;
        for (int j = 0; j < kRisers && out.top[k]; ++j)
            if (j != k && out.index[j] >= 0 && Under(tree, out.index[k], out.index[j])) out.top[k] = false;
    }
    const auto& leg = tree.bone[out.index[kLegs + 1]];
    if (leg.parent < 0 || leg.parent >= tree.boneCount) return false;
    const auto& above = tree.bone[leg.parent].world;
    out.transposed = Transposed(Read(above.rotate), Read(above.translate), above.scale, Read(leg.local.translate),
        Read(leg.world.translate));
    return true;
}

// How the gun sits in the hand, from a settled crouch. While the stand is drawn the gun is placed from this and the
// posed hand, never from where the gun was last found: that may be where this put it, and it would drift further
// each time.
struct Grip { Rel rel; bool known = false; } grip;

void Remember(const RE::BSFlattenedBoneTree& tree, const RE::NiTransform& body) {
    Layout layout;
    if (!Frame(tree, layout)) return;
    for (int k = 0; k < kRisers; ++k) {
        const int i = layout.index[k];
        const int parent = i < 0 ? -1 : tree.bone[i].parent;
        crouch.has[k] = i >= 0 && (layout.top[k] || (parent >= 0 && parent < tree.boneCount));
        if (crouch.has[k])
            crouch.bone[k] = Relative(layout.top[k] ? body : tree.bone[parent].world, tree.bone[i].world,
                layout.transposed);
    }
    static const RE::BSFixedString weapon{"Weapon"};
    if (const int w = Find(tree, weapon); w >= 0) {
        const int hand = tree.bone[w].parent;
        if (hand >= 0 && hand < tree.boneCount) {
            const Rel r = Relative(tree.bone[hand].world, tree.bone[w].world, layout.transposed);
            if (Length(r.at) < 30.0) {  // further than that is not in the hand
                if (!grip.known) spdlog::info("Pose: grip learnt, gun {:.1f} from the hand", Length(r.at));
                grip = {r, true};
            }
        }
    }
    if (!crouch.known) spdlog::info("Pose: crouch pose learnt");
    crouch.known = true;
}

// Returns how far the hips moved, down being negative.
double Duck(RE::BSFlattenedBoneTree& tree, const RE::NiTransform& body, double share) {
    Layout layout;
    if (!crouch.known || !Frame(tree, layout)) return 0;
    const int count = tree.boneCount;
    // Where each bone from the top ones down sits on what is above it, as animated, the named ones taken towards the
    // crouch.
    std::vector<int> under;
    std::vector<Rel> rel;
    std::vector<char> top;
    for (int i = 0; i < count; ++i) {
        int named = -1;
        bool wanted = false;
        for (int k = 0; k < kRisers; ++k) {
            if (layout.index[k] == i) named = k;
            if (layout.top[k] && Under(tree, i, layout.index[k])) wanted = true;
        }
        if (!wanted) continue;
        const bool onBody = named >= 0 && layout.top[named];
        const int parent = tree.bone[i].parent;
        if (!onBody && (parent < 0 || parent >= count)) continue;
        Rel r = Relative(onBody ? body : tree.bone[parent].world, tree.bone[i].world, layout.transposed);
        if (named >= 0 && crouch.has[named]) {
            r.turn = Blend(r.turn, crouch.bone[named].turn, share);
            r.at = r.at + (crouch.bone[named].at - r.at) * share;
        }
        under.push_back(i);
        rel.push_back(r);
        top.push_back(onBody);
    }
    const int hips = layout.index[0] >= 0 ? layout.index[0] : layout.index[1];
    if (hips < 0) return 0;
    const float was = tree.bone[hips].world.translate.z;
    // Put together again from the top down: a parent before its children, however the array is ordered.
    std::vector<char> done(static_cast<std::size_t>(count), 1);
    for (const int i : under) done[i] = 0;
    for (bool moved = true; moved;) {
        moved = false;
        for (std::size_t n = 0; n < under.size(); ++n) {
            const int i = under[n];
            const int parent = tree.bone[i].parent;
            if (done[i] || (!top[n] && !done[parent])) continue;
            const RE::NiTransform& above = top[n] ? body : tree.bone[parent].world;
            const Mat frame = Into(above, layout.transposed);
            auto& world = tree.bone[i].world;
            const RE::NiTransform before = world;
            const Mat turn = Multiply(frame, rel[n].turn);
            const Vec at = Read(above.translate) + Apply(frame, rel[n].at) * (above.scale > 0 ? above.scale : 1.0);
            Write(layout.transposed ? Transpose(turn) : turn, world.rotate);
            world.translate = {static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z)};
            changed.push_back({i, before, world});
            done[i] = 1;
            moved = true;
        }
    }
    return std::clamp<double>(tree.bone[hips].world.translate.z - was, -80.0, 0.0);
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

// The drawn gun does not always hang from a node the tree knows about, and is then left where the animation had it
// while the hand moves away. Whatever was not carried is moved here, by as much as its bone moved.
void CarryGun(RE::BSFlattenedBoneTree& tree, RE::NiUpdateData& data) {
    static const RE::BSFixedString name{"Weapon"};
    const int i = Find(tree, name);
    const auto was = std::find_if(changed.begin(), changed.end(), [i](const Changed& c) { return c.index == i; });
    if (i < 0 || was == changed.end()) return;
    const int parent = tree.bone[i].parent;
    if (parent < 0 || parent >= tree.boneCount) return;
    auto* model = const_cast<RE::NiAVObject*>(playerModel.load());
    auto* gun = model ? model->GetObjectByName(name) : nullptr;
    if (!gun) return;
    const RE::NiTransform& before = was->was;
    const RE::NiTransform& after = tree.bone[i].world;
    const Vec from = Read(before.translate), to = Read(after.translate), at = Read(gun->world.translate);
    const double move = Length(to - from), toOld = Length(at - from), toNew = Length(at - to);
    static int told = 0;
    if (move > 5.0 && told < 3) {
        ++told;
        const char* over = gun->parent ? gun->parent->name.c_str() : nullptr;
        spdlog::info("Pose: gun bone moved {:.0f}; drawn gun {:.0f} from old, {:.0f} from new; bone node {}, on '{}'",
            move, toOld, toNew, tree.bone[i].node ? (tree.bone[i].node.get() == gun ? "is it" : "another") : "none",
            over ? over : "?");
    }
    if (move < 0.5 || toNew <= toOld) return;  // already carried
    const auto& above = tree.bone[parent].world;
    const bool transposed = Transposed(Read(above.rotate), Read(above.translate), above.scale,
        Read(tree.bone[i].local.translate), to);
    const Mat turn = Multiply(Into(after, transposed), Transpose(Into(before, transposed)));
    const Vec moved = to + Apply(turn, at - from);
    Write(Turned(Read(gun->world.rotate), turn, transposed), gun->world.rotate);
    gun->world.translate = {static_cast<float>(moved.x), static_cast<float>(moved.y), static_cast<float>(moved.z)};
    if (auto* node = gun->IsNode())
        for (auto& child : node->children)
            if (child) child->Update(data);
}

void HoldGun(RE::BSFlattenedBoneTree& tree, RE::NiUpdateData& data) {
    static const RE::BSFixedString weapon{"Weapon"};
    auto* model = const_cast<RE::NiAVObject*>(playerModel.load());
    const int w = Find(tree, weapon);
    auto* gun = model && w >= 0 ? model->GetObjectByName(weapon) : nullptr;
    const int parent = w < 0 ? -1 : tree.bone[w].parent;
    Layout layout;
    if (!grip.known || !gun || parent < 0 || parent >= tree.boneCount || !Frame(tree, layout)) {
        heldGun = nullptr;
        return;
    }
    const auto& hand = tree.bone[parent].world;
    const Mat frame = Into(hand, layout.transposed);
    const Mat turn = Multiply(frame, grip.rel.turn);
    const Vec at = Read(hand.translate) + Apply(frame, grip.rel.at) * (hand.scale > 0 ? hand.scale : 1.0);
    auto& world = tree.bone[w].world;
    const RE::NiTransform was = world;
    Write(layout.transposed ? Transpose(turn) : turn, world.rotate);
    world.translate = {static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z)};
    changed.push_back({w, was, world});
    {
        std::scoped_lock lock{gunGuard};
        gunOnBody = Relative(model->world, world, layout.transposed);
        gunTransposed = layout.transposed;
    }
    heldGun = gun;
    gun->world = world;
    if (auto* node = gun->IsNode())
        for (auto& child : node->children)
            if (child) child->Update(data);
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
    const double share = duck.load();
    double moved = 0;
    if (const auto* model = playerModel.load()) {
        if (learn.load()) Remember(tree, model->world);
        if (share > 0.005) moved = Duck(tree, model->world, std::min(share, 1.0));
    }
    dropped = static_cast<float>(moved);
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
    if (!changed.empty()) {
        Settle(tree, data);
        CarryGun(tree, data);
    }
    if (share > 0.005)
        HoldGun(tree, data);
    else
        heldGun = nullptr;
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
    REL::Relocation<std::uintptr_t> node{ RE::VTABLE::NiNode[0] };
    worlds[0] = reinterpret_cast<WorldFn>(node.write_vfunc(0x34, &World<0>));
    REL::Relocation<std::uintptr_t> fade{ RE::VTABLE::BSFadeNode[0] };
    worlds[1] = reinterpret_cast<WorldFn>(fade.write_vfunc(0x34, &World<1>));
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
    // All of the crouch is drawn while the game stands them up, then as little as the stick asks. Once back down it
    // is held a moment longer, over the game's own way down.
    const auto cover = CurrentLean();
    static double holding = 0, share = 0;
    if (cover.up) {
        holding = 0.6;
        share = 1.0 - std::clamp(cover.rise, 0.0, 1.0);
    } else {
        holding = std::max(0.0, holding - dt);
        share = holding > 0 ? std::min(1.0, holding / 0.25) : 0.0;
    }
    duck = static_cast<float>(able ? share : 0.0);
    if (duck.load() <= 0.005f) heldGun = nullptr;
    static int drawn = 0;
    static bool silent = false;
    drawn = heldGun.load() ? drawn + 1 : 0;
    if (drawn > 30 && gunUpdates.load() == 0 && !silent) {
        silent = true;
        spdlog::warn("Pose: the drawn gun's node is never worked out through the hook");
    }
    const double yaw = player.data.angle.z;
    const auto& place = player.data.location;
    const double moved = std::hypot(place.x - lastPlace.x, place.y - lastPlace.y);
    // The game says "crouched" as soon as the button is pressed, before the body has got down.
    static double downFor = 0;
    downFor = player.IsSneaking() ? downFor + dt : 0.0;
    learn = able && have && moved < 0.5 && downFor > 0.6 && !cover.up && holding == 0;
    if (!able) dropped = 0;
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

double RiseHeight() { return dropped.load(); }

void KeepGun() {
    if (duck.load() <= 0.005f) return;
    std::scoped_lock lock{guard};
    auto* model = const_cast<RE::NiAVObject*>(playerModel.load());
    if (!model || !changedTree) return;
    static const RE::BSFixedString weapon{"Weapon"}, hand{"RArm_Hand"};
    auto* gun = model->GetObjectByName(weapon);
    bool ours = false;  // only a tree the gun still hangs from is touched
    for (const RE::NiAVObject* at = gun ? gun->parent : nullptr; at; at = at->parent)
        if (at == changedTree) ours = true;
    static int told = 0;
    if (!ours) {
        if (told == 0) spdlog::warn("Pose: the drawn gun does not hang from the posed skeleton");
        told = std::max(told, 1);
        return;
    }
    auto& tree = *changedTree;
    const int w = Find(tree, weapon), h = Find(tree, hand);
    if (w < 0 || h < 0) return;
    const double gunOff = Length(Read(gun->world.translate) - Read(tree.bone[w].world.translate));
    auto* over = gun->parent;
    const double handOff = over && over->name == hand
        ? Length(Read(over->world.translate) - Read(tree.bone[h].world.translate)) : -1.0;
    if (told < 30 && (gunOff > 1.0 || handOff > 1.0 || told < 4)) {
        ++told;
        spdlog::info("Pose: late check, gun {:.0f} from its bone, hand node {:.0f} from its bone, hips drawn {:.0f}",
            gunOff, handOff, dropped.load());
    }
    if (gunOff <= 1.0 && handOff <= 1.0) return;
    if (handOff > 1.0) over->world = tree.bone[h].world;
    gun->world = tree.bone[w].world;
    RE::NiUpdateData data;
    if (auto* node = gun->IsNode())
        for (auto& child : node->children)
            if (child) child->Update(data);
}

void ResetPose() {
    heldGun = nullptr;
    playerModel = nullptr;
    std::scoped_lock lock{guard};
    changed.clear();
    changedTree = nullptr;
    lean = {};
    look = {};
    have = false;
    duck = 0;
    dropped = 0;
    learn = false;
}
}
