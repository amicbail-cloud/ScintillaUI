#include "PluginState.h"
#include "Grab.h"
#include "GrabCore.h"
#include "Pose.h"
#include "Select.h"
#include "Movement.h"
#include "Live.h"

// How it works. The game is about to put a loose item in the pack when its base form's Activate is called. That call is
// held back while the character reaches for the item, the item's model rides the hand to the hip, and then the call is
// made. Anything that gets in the way makes it at once, so a thing asked for is never lost. Holding the pickup until
// the hand arrives follows Animated Interactions for Skyrim (github.com/Monitor221hz/skyrim-animated-interactions-ng);
// no code is taken from it.
//
// Containers and bodies are left to the game. What they hold is counted, and when something goes from the one being
// offered, the hand is laid on it.
namespace Scintilla::Plugin {
namespace {
using namespace Scintilla::Grab;

GrabOptions wanted;
bool installed = false;

using TakeFn = bool (*)(RE::TESForm*, RE::TESObjectREFR*, RE::TESObjectREFR*, RE::TESBoundObject*, std::int32_t);
constexpr std::size_t kActivateSlot = 0x40;  // TESForm::Activate
constexpr std::size_t kKinds = 8;
std::array<TakeFn, kKinds> takes{};

struct Job {
    RE::ObjectRefHandle ref;
    std::uint32_t id = 0;
    TakeFn take = nullptr;
    RE::TESForm* base = nullptr;
    RE::TESBoundObject* object = nullptr;
    std::int32_t count = 1;
    int side = -1;
    bool crouch = false;     // the motion starts by crouching
    bool crouched = false;   // we did the crouching, so we stand them up again
    bool taken = false;      // it is in the pack
    double t = 0;
    double under = 3;        // how far the model's middle stands off the palm
    bool moved = false;      // the model has been moved
    bool told = false;       // how the hand did is in the log
    bool measured = false;   // how far short the hand was is in the log
    bool attract = false;    // it flies to the body: no hand in it
    double length = 0;       // of that flight, in seconds
    std::optional<Anchor> anchor;  // where it sits in the closed hand
    std::optional<Vec> wrist;      // where the hand was last seen
    Grip grip{};                   // how the hand lies as it takes hold
    bool rest = false;             // a container or a body: a hand on it as things are taken
    Vec touch;                     // the place it rests
    double last = 0;               // when something was last taken from it
    RE::NiMatrix3 turned{};        // the model's own turn
    RE::NiPoint3 home{}, offset{}, start{};  // the model's own place, and its middle
    RE::NiPoint3 stood{}, placed{};          // where the player started, and where the model was last put
    // The physics taken off the model while it rides the hand, to go back on.
    std::vector<std::pair<RE::NiPointer<RE::NiAVObject>, RE::NiPointer<RE::NiCollisionObject>>> physics;
};
std::optional<Job> job;
bool taking = false;  // the game's own call is being made now
std::atomic<bool> screen{false};  // the container screen has opened since it was last looked for

// The container or body last offered, and how much it held.
struct Watch {
    RE::ObjectRefHandle ref;
    int count = -1;
    double since = 0;  // since it was last the one offered
} watch;

bool ThirdPerson() {
    const auto* camera = RE::PlayerCamera::GetSingleton();
    return camera && camera->currentState && camera->currentState->id.get() == RE::CameraStates::k3rdPerson;
}

Held InHand(RE::PlayerCharacter& player) {
    WeaponTraits traits = Scintilla::Live::HeldTraits();
    traits.drawn = player.GetWeaponMagicDrawn();
    return HeldKind(traits);
}

void NoHands() {
    static std::chrono::steady_clock::time_point last{};
    const auto now = std::chrono::steady_clock::now();
    if (now - last < std::chrono::seconds(1)) return;
    last = now;
    RE::SendHUDMessage::ShowHUDMessage("No hands free", nullptr, false, false);
}

// Both hands are on the weapon and the player has asked for one to be free first.
bool Blocked(RE::PlayerCharacter& player) {
    return wanted.mode == Pickup::Grab && wanted.needFreeHand && ThirdPerson() && !RE::PowerArmor::ActorInPowerArmor(player) &&
        InHand(player) == Held::TwoHanded;
}

// The model is moved, never the reference, so a save or a failed pickup leaves the thing where it lay.
RE::NiAVObject* Model(RE::TESObjectREFR& ref) {
    auto* node = ref.Get3D();
    if (!node || !node->parent) return nullptr;
    const auto& above = node->parent->world;
    for (int i = 0; i < 3; ++i)
        if (std::abs(above.rotate.entry[i][i] - 1.0F) > 0.01F) return nullptr;  // only under an unturned parent
    return std::abs(above.scale - 1.0F) < 0.01F ? node : nullptr;
}

void Place(RE::NiAVObject& node, const RE::NiPoint3& local) {
    node.local.translate = local;
    RE::NiUpdateData update;
    node.Update(update);
}

// The model is put with its middle at `middle`, turned by `turn` from the way it lay.
void MoveModel(const Job& j, RE::NiAVObject& node, Vec middle, const Pose::Mat& turn) {
    Pose::Mat stored{};
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k) stored[i][k] = j.turned.entry[i][k];
    const Pose::Mat now = Pose::Turned(stored, turn, RotationsTransposed());
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k) node.local.rotate.entry[i][k] = static_cast<float>(now[i][k]);
    const Vec offset = Pose::Apply(turn, {j.offset.x, j.offset.y, j.offset.z});
    const auto& above = node.parent->world.translate;
    Place(node, {static_cast<float>(middle.x - offset.x) - above.x, static_cast<float>(middle.y - offset.y) - above.y,
        static_cast<float>(middle.z - offset.z) - above.z});
}

// While a model has its physics, every update puts it back where the physics has it, so it cannot be moved by hand.
void SetAside(Job& j, RE::NiAVObject& object, int depth = 0) {
    if (object.collisionObject) {
        j.physics.emplace_back(RE::NiPointer<RE::NiAVObject>{ &object }, object.collisionObject);
        object.collisionObject.reset();
    }
    if (auto* node = object.IsNode(); node && depth < 8)
        for (auto& child : node->children)
            if (child) SetAside(j, *child, depth + 1);
}

// Always before the game takes the thing or unloads it, or its body is left behind in the world.
void GiveBack(Job& j) {
    for (auto& [object, collision] : j.physics) object->collisionObject = collision;
    j.physics.clear();
}

void PutBack(const Job& j) {
    const auto ref = j.ref.get();
    if (!j.moved || !ref || ref->IsDisabled() || ref->IsDeleted()) return;
    if (auto* node = Model(*ref)) {
        node->local.rotate = j.turned;
        Place(*node, j.home);
    }
}

// The game's own crouch. Setting it changes the state; the animation has to be told to move.
void Crouch(RE::PlayerCharacter& player, bool down) {
    if (player.IsSneaking() == down) return;
    player.SetSneaking(down);
    static const RE::BSFixedString rise{ "sneakStop" }, duck{ "sneakStart" };
    const bool played = player.NotifyAnimationGraphImpl(down ? duck : rise);
    spdlog::info("Grab: {} (animation {})", down ? "crouching" : "standing up", played ? "taken" : "refused");
}

// The pickup the game asked for, made now.
void Take(Job& j) {
    if (j.taken) return;
    j.taken = true;
    GiveBack(j);
    const auto ref = j.ref.get();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!ref || !player || ref->IsDisabled() || ref->IsDeleted()) return;
    taking = true;
    const bool done = j.take(j.base, ref.get(), player, j.object, j.count);
    taking = false;
    if (!done) PutBack(j);
    spdlog::info("Grab: {:08X} {}", j.id, !done ? "not taken by the game" : "taken");
}

// What the arm was asked to do, for the log: how hard it was pushed says which pickups looked wrong.
void ReportArm(std::uint32_t id) {
    const auto report = TakeArmReport();
    if (report.reach <= 0) return;
    spdlog::info("Grab: {:08X} arm: reach {:.0f}% of its length, wrist asked {:.0f} deg, forearm asked {:.0f} deg, elbow "
        "swung {:.0f} deg in one step at most", id, report.reach * 100, report.wrist * 180 / std::numbers::pi,
        report.twist * 180 / std::numbers::pi, report.jump * 180 / std::numbers::pi);
}

void End(RE::PlayerCharacter* player) {
    if (!job) return;
    GiveBack(*job);
    if (job->crouched && player) Crouch(*player, false);
    ReportArm(job->id);
    SetTakePose({});
    job.reset();
}

void Finish(RE::PlayerCharacter* player, const char* why) {
    if (!job) return;
    spdlog::info("Grab: finished early ({})", why);
    if (!job->rest) Take(*job);
    End(player);
}

// How far a thing's middle stands off the palm: half its size the way the palm faces, from the bounds of its base
// object, as it lies.
double PalmGap(RE::TESObjectREFR& ref, const RE::NiAVObject& node, Vec palm) {
    const auto* bound = ref.GetObjectReference();
    if (!bound) return 3.0;
    const auto& low = bound->boundData.boundMin;
    const auto& high = bound->boundData.boundMax;
    const double scale = node.world.scale * 0.5;
    const Vec half{(high.x - low.x) * scale, (high.y - low.y) * scale, (high.z - low.z) * scale};
    Pose::Mat rotate{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) rotate[i][j] = node.world.rotate.entry[i][j];
    return 1.5 + std::clamp(Pose::Extent(rotate, RotationsTransposed(), half, palm), 0.5, 12.0);
}

// Whether a thing lies flat, from the bounds of its base object as it lies.
bool LyingFlat(RE::TESObjectREFR& ref, const RE::NiAVObject& node) {
    const auto* bound = ref.GetObjectReference();
    if (!bound) return false;
    const auto& low = bound->boundData.boundMin;
    const auto& high = bound->boundData.boundMax;
    const double scale = node.world.scale * 0.5;
    const Vec half{(high.x - low.x) * scale, (high.y - low.y) * scale, (high.z - low.z) * scale};
    Pose::Mat rotate{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) rotate[i][j] = node.world.rotate.entry[i][j];
    const auto across = [&](Vec way) { return Pose::Extent(rotate, RotationsTransposed(), half, way); };
    return LiesFlat(across({0, 0, 1}), across({1, 0, 0}), across({0, 1, 0}));
}

// Where the shoulder will be, near enough, to tell how a thing is reached for.
Vec ShoulderAt(const RE::NiPoint3& at, double heading, int side, bool low) {
    return Vec{at.x, at.y, at.z + (low ? 68.0 : 100.0)} + Pose::Right(heading) * (side * 9.0);
}

// The place on a container or a body for a hand to go, and which way that place faces.
std::optional<Touch> Spot(RE::PlayerCharacter& player, RE::TESObjectREFR& ref) {
    auto* model = ref.Get3D();
    const auto* bound = ref.GetObjectReference();
    if (!model || !bound) return std::nullopt;
    const auto& at = player.data.location;
    if (ref.As<RE::Actor>()) {
        // A body lies wherever it was thrown: the nearer of its chest and its hips.
        static const RE::BSFixedString chest{"SPINE2"}, hips{"COM"};
        std::optional<Vec> best;
        for (const auto* name : {&chest, &hips}) {
            const auto* bone = model->GetObjectByName(*name);
            if (!bone) continue;
            const Vec p{bone->world.translate.x, bone->world.translate.y, bone->world.translate.z};
            if (!best || std::hypot(p.x - at.x, p.y - at.y) < std::hypot(best->x - at.x, best->y - at.y)) best = p;
        }
        if (!best) return std::nullopt;
        return Touch{*best + Vec{0, 0, 7}, {0, 0, 1}};
    }
    const auto& low = bound->boundData.boundMin;
    const auto& high = bound->boundData.boundMax;
    const double scale = model->world.scale, turn = ref.data.angle.z;
    const Vec origin{ref.data.location.x, ref.data.location.y, ref.data.location.z};
    const Vec across = Pose::Right(turn), along = Pose::Forward(turn), from{at.x, at.y, at.z + 85.0};
    const Vec off = from - origin;
    const Touch local = OnBox({Pose::Dot(off, across), Pose::Dot(off, along), off.z},
        {low.x * scale, low.y * scale, low.z * scale}, {high.x * scale, high.y * scale, high.z * scale}, 6.0);
    const auto world = [&](Vec v) { return across * v.x + along * v.y + Vec{0, 0, v.z}; };
    return Touch{origin + world(local.at), world(local.normal)};
}

// How many things a container or body holds, or -1 while the game has not filled it.
int Contents(RE::TESObjectREFR& ref) {
    auto* list = ref.inventoryList;
    if (!list) return -1;
    RE::BSAutoReadLock lock{list->rwLock};
    int total = 0;
    for (const auto& entry : list->data)
        if (entry.object) total += static_cast<int>(entry.GetCount());
    return total;
}

bool Lootable(RE::TESObjectREFR& ref) {
    if (auto* actor = ref.As<RE::Actor>()) return actor->IsDead(false);
    const auto* base = ref.GetObjectReference();
    return base && base->GetFormType() == RE::ENUM_FORM_ID::kCONT;
}

// A hand laid on a container or a body something has just been taken from.
void TouchContainer(RE::PlayerCharacter& player, RE::TESObjectREFR& ref) {
    if (!wanted.containers || !ThirdPerson() || player.lifeState != 0 || player.knockState != 0 || player.IsSwimming() ||
        player.interactingState != static_cast<RE::INTERACTING_STATE>(0) || RE::PowerArmor::ActorInPowerArmor(player))
        return;
    if (job && job->rest && job->id == ref.GetFormID()) {
        // Still there, or on the way back: it stays, or goes out again from where it had got to.
        const auto now = Rest(job->t, job->crouch, RestLet(job->last, job->crouch));
        if (job->t >= RestLet(job->last, job->crouch)) job->t = RestResume(now.arm, job->crouch);
        job->last = job->t;
        return;
    }
    if (job && !job->rest) return;  // a pickup is being acted: that hand is busy
    const auto pad = Scintilla::Live::ReadPadAim();
    if (FacingForAction() || (player.GetWeaponMagicDrawn() && (pad.aim || pad.attack))) return;
    const auto spot = Spot(player, ref);
    if (!spot) return;

    const auto& at = player.data.location;
    const double dx = spot->at.x - at.x, dy = spot->at.y - at.y, heading = player.data.angle.z;
    const double flat = std::hypot(dx, dy), height = spot->at.z - at.z;
    const double angle = std::remainder(std::atan2(dx, dy) - heading, 2.0 * std::numbers::pi);
    if (flat > kRestFlat || height > kReachUp || height < -kReachDown || std::abs(angle) > kFront) {
        spdlog::info("Grab: {:08X} out of a hand's way ({:.0f} off, {:.0f} up)", ref.GetFormID(), flat, height);
        return;
    }
    const Hand hand = Choose(InHand(player), wanted.needFreeHand, dx * std::cos(heading) - dy * std::sin(heading));
    if (hand == Hand::None) return;

    const bool down = job && job->crouched;
    if (job) End(nullptr);
    Job j;
    j.rest = true;
    j.crouched = down;
    j.stood = at;
    j.ref = ref.GetHandle();
    j.id = ref.GetFormID();
    j.side = hand == Hand::Left ? -1 : 1;
    j.crouch = height < kRestCrouch && !player.IsSneaking();
    j.touch = spot->at;
    j.under = 2.0;
    j.grip = Laid(ShoulderAt(at, heading, j.side, j.crouch || down || player.IsSneaking()), *spot, Pose::Forward(heading));
    job = j;
    if (j.crouch) {
        Crouch(player, true);
        job->crouched = true;
    }
    spdlog::info("Grab: {:08X} '{}', taken from: {} hand on {} of it, {:.0f} off, {:.0f} up{}", j.id,
        ref.GetDisplayFullName(), j.side < 0 ? "left" : "right", spot->normal.z > 0.7 ? "the top" : "the side", flat,
        height, j.crouch ? ", crouching" : "");
}

// Counts what the offered container holds, and lays a hand on it when something goes.
void WatchStep(RE::PlayerCharacter& player, float delta, bool menu) {
    const auto* ui = RE::UI::GetSingleton();
    const bool looking = ui && ui->GetMenuOpen(RE::BSFixedString("ContainerMenu"));
    if (screen.exchange(false) || looking || menu) {
        watch.count = -1;  // what moves in a screen is not acted out
        return;
    }
    watch.since += std::clamp<double>(delta, 0.0, 0.1);
    if (const auto offered = PromptTarget(); offered && Lootable(*offered)) {
        if (watch.ref != offered->GetHandle()) {
            watch.ref = offered->GetHandle();
            watch.count = -1;
        }
        watch.since = 0;
    }
    const auto ref = watch.ref.get();
    // The last thing out can take the prompt away with it, so it is watched a moment longer than it is offered.
    if (!ref || watch.since > 0.5) {
        watch.count = -1;
        if (!ref || watch.since > 2.0) watch.ref = {};
        return;
    }
    const int now = Contents(*ref);
    const bool taken = watch.count >= 0 && now >= 0 && now < watch.count;
    watch.count = now;
    if (taken) TouchContainer(player, *ref);
}

// The hand on a container, once per update: on to it, there while more is taken, and back.
void RestStep(RE::PlayerCharacter& player, float delta, bool menu) {
    auto& j = *job;
    const auto& at = player.data.location;
    const bool broken = !ThirdPerson() || player.lifeState != 0 || player.knockState != 0 || FacingForAction();
    const bool walked = std::hypot(at.x - j.stood.x, at.y - j.stood.y) > 30.0;
    if (menu || broken || walked) { End(&player); return; }
    j.t += std::clamp<double>(delta, 0.0, 0.05) * wanted.speed;
    const auto now = Rest(j.t, j.crouch, RestLet(j.last, j.crouch));
    if (now.done) { End(&player); return; }

    const double heading = player.data.angle.z;
    TakePose pose;
    pose.arm = now.arm;
    pose.side = j.side;
    pose.x = j.touch.x;
    pose.y = j.touch.y;
    pose.z = j.touch.z;
    pose.curl = now.curl;
    pose.under = j.under;
    pose.fingers = j.grip.fingers;
    pose.palm = j.grip.palm;
    pose.toward = std::atan2(j.touch.x - at.x, j.touch.y - at.y);
    const bool low = j.crouched || player.IsSneaking();
    pose.twist = std::clamp(std::remainder(pose.toward - heading, 2.0 * std::numbers::pi), -1.0, 1.0) * (low ? 0.5 : 1.0);
    pose.lean = BendFor(j.touch.z - at.z, low) * wanted.bend;
    SetTakePose(pose);
}

// Whether to act a pickup out. True if the game's call has been dealt with.
bool Begin(int kind, RE::TESForm* base, RE::TESObjectREFR* ref, RE::TESBoundObject* object, std::int32_t count) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || wanted.mode == Pickup::Normal || !ThirdPerson() || player->lifeState != 0 || player->knockState != 0)
        return false;
    // Attracting needs no body to act it, so only the grab has these to mind.
    const bool byHand = wanted.mode == Pickup::Grab;
    if (byHand && (player->IsSwimming() || player->interactingState != static_cast<RE::INTERACTING_STATE>(0) ||
        RE::PowerArmor::ActorInPowerArmor(*player)))
        return false;
    // Only what the player is being offered: scripts and other mods hand things over as they always did.
    const auto offered = PromptTarget();
    if (!offered || offered.get() != ref) return false;
    if (job && job->id == ref->GetFormID()) return true;  // already on its way
    if (Blocked(*player)) { NoHands(); return true; }
    const auto pad = Scintilla::Live::ReadPadAim();
    if (byHand && (FacingForAction() || (player->GetWeaponMagicDrawn() && (pad.aim || pad.attack))))
        return false;  // busy: at once
    const auto* node = Model(*ref);
    if (!node) return false;

    const auto& at = player->data.location;
    const RE::NiPoint3 middle = node->worldBound.center;
    const double dx = middle.x - at.x, dy = middle.y - at.y, heading = player->data.angle.z;
    const double flat = std::hypot(dx, dy), height = middle.z - at.z;
    const double angle = std::remainder(std::atan2(dx, dy) - heading, 2.0 * std::numbers::pi);
    if (byHand && !Reachable(flat, height, angle, wanted.reach)) return false;
    const Hand hand = byHand ? Choose(InHand(*player), wanted.needFreeHand,
        dx * std::cos(heading) - dy * std::sin(heading)) : Hand::Left;
    if (hand == Hand::None) { NoHands(); return true; }

    // Already down for the last one: stay down for this, and stand after it.
    const bool down = job && job->crouched;
    if (job) {
        job->crouched = false;
        Finish(player, "another was picked");
    }
    Job j;
    j.crouched = down;
    j.stood = at;
    j.ref = ref->GetHandle();
    j.id = ref->GetFormID();
    j.take = takes[static_cast<std::size_t>(kind)];
    j.base = base;
    j.object = object;
    j.count = count;
    j.side = hand == Hand::Left ? -1 : 1;
    j.attract = !byHand;
    j.length = AttractTime(std::hypot(flat, height));
    j.crouch = byHand && height < kFloor && !player->IsSneaking();
    j.home = node->local.translate;
    j.turned = node->local.rotate;
    j.offset = {middle.x - node->world.translate.x, middle.y - node->world.translate.y,
        middle.z - node->world.translate.z};
    j.start = middle;
    const bool flat_thing = LyingFlat(*ref, *node);
    j.grip = GripFor(ShoulderAt(at, heading, j.side, j.crouch || down || player->IsSneaking()), {middle.x, middle.y, middle.z},
        Pose::Forward(heading), Pose::Right(heading) * static_cast<double>(j.side), flat_thing);
    j.under = PalmGap(*ref, *node, j.grip.palm);
    job = j;
    if (j.crouch) {
        Crouch(*player, true);
        job->crouched = true;
    }
    if (j.attract)
        spdlog::info("Grab: {:08X} '{}' attracted, {:.0f} off, {:.0f} up", j.id, ref->GetDisplayFullName(), flat, height);
    else
        spdlog::info("Grab: {:08X} '{}', {} hand, {:.0f} off, {:.0f} up, {:.1f} off the palm{}{}", j.id,
            ref->GetDisplayFullName(), j.side < 0 ? "left" : "right", flat, height, j.under,
            flat_thing ? ", lying flat" : "", j.crouch ? ", crouching" : "");
    return true;
}

template <std::size_t Kind>
bool Activated(RE::TESForm* base, RE::TESObjectREFR* ref, RE::TESObjectREFR* actor, RE::TESBoundObject* object,
    std::int32_t count) {
    if (!taking && ref && actor && actor == RE::PlayerCharacter::GetSingleton()) {
        bool held = false;
        Guard([&] {
            held = Begin(static_cast<int>(Kind), base, ref, object, count);
        });
        if (held) return true;
    }
    return takes[Kind](base, ref, actor, object, count);
}

template <std::size_t Kind>
void Hook(REL::ID id) {
    REL::Relocation<std::uintptr_t> table{ id };
    // Read first, so the hook never runs without somewhere to go on to.
    takes[Kind] = reinterpret_cast<const TakeFn*>(table.address())[kActivateSlot];
    table.write_vfunc(kActivateSlot, &Activated<Kind>);
}

// Both hands on a weapon, with a free one asked for: the activate button does nothing to anything that holds loot.
bool Loot(RE::TESObjectREFR& ref) {
    const auto* base = ref.GetObjectReference();
    if (!base) return false;
    using Form = RE::ENUM_FORM_ID;
    switch (base->GetFormType()) {
        case Form::kKEYM: case Form::kNOTE: case Form::kAMMO: case Form::kALCH: case Form::kWEAP: case Form::kARMO:
        case Form::kBOOK: case Form::kMISC: case Form::kCONT:
            return true;
        case Form::kNPC_: {
            auto* actor = ref.As<RE::Actor>();
            return actor && actor->IsDead(false);
        }
        default:
            return false;
    }
}

using HandleFn = bool (*)(RE::BSInputEventUser*, const RE::InputEvent*);
HandleFn handles = nullptr;

bool Handles(RE::BSInputEventUser* self, const RE::InputEvent* event) {
    bool refused = false;
    if (event && event->eventType.get() == RE::INPUT_EVENT_TYPE::kButton) {
        Guard([&] {
            const auto* button = static_cast<const RE::ButtonEvent*>(event);
            if (std::string_view(button->QUserEvent().c_str()) != "Activate") return;
            auto* player = RE::PlayerCharacter::GetSingleton();
            const auto offered = player ? PromptTarget() : RE::NiPointer<RE::TESObjectREFR>{};
            if (!offered || !Loot(*offered) || !Blocked(*player)) return;
            if (button->QJustPressed()) NoHands();
            refused = true;
        });
    }
    return !refused && handles(self, event);
}

}

void ConfigureGrab(const GrabOptions& chosen) {
    wanted = chosen;
    constexpr const char* modes[]{"normal Fallout", "item attract", "grab item"};
    spdlog::info("Grab: {} ({} with a two handed weapon, reach {:.0f}%, hand on containers {})",
        modes[static_cast<int>(wanted.mode)], wanted.needFreeHand ? "needs a free hand" : "one handed", wanted.reach * 100,
        wanted.containers ? "on" : "off");
}

void InstallGrab() {
    if (installed) return;
    installed = true;
    Hook<0>(RE::VTABLE::TESObjectMISC[0]);
    Hook<1>(RE::VTABLE::TESObjectWEAP[0]);
    Hook<2>(RE::VTABLE::TESObjectARMO[0]);
    Hook<3>(RE::VTABLE::TESAmmo[0]);
    Hook<4>(RE::VTABLE::AlchemyItem[0]);
    Hook<5>(RE::VTABLE::TESObjectBOOK[0]);
    Hook<6>(RE::VTABLE::BGSNote[0]);
    Hook<7>(RE::VTABLE::TESKey[0]);
    REL::Relocation<std::uintptr_t> activate{ RE::VTABLE::ActivateHandler[0] };
    handles = reinterpret_cast<const HandleFn*>(activate.address())[1];
    activate.write_vfunc(0x1, &Handles);  // ShouldHandleEvent
    spdlog::info("Grab: ready");
}

void GrabContainerMenu() { screen = true; }

bool Grabbing() { return job && !job->attract; }

void GrabStep(RE::PlayerCharacter& player, float delta, bool menu) {
    WatchStep(player, delta, menu);
    if (!job) return;
    const auto ref = job->ref.get();
    if (!job->taken && (!ref || ref->IsDisabled() || ref->IsDeleted())) { End(&player); return; }
    if (job->rest) { RestStep(player, delta, menu); return; }
    if (menu) { Finish(&player, "a menu opened"); return; }
    if (!ThirdPerson() || player.lifeState != 0 || player.knockState != 0 || (!job->attract && FacingForAction())) {
        Finish(&player, "interrupted");
        return;
    }
    const auto& at = player.data.location;
    const double dt = std::clamp<double>(delta, 0.0, 0.05) * wanted.speed;
    if (job->attract) {
        job->t += dt;
        auto* node = ref ? Model(*ref) : nullptr;
        if (job->t >= job->length || !node) { Take(*job); End(&player); return; }
        if (!job->moved) SetAside(*job, *node);
        const Vec body{at.x, at.y, at.z + (player.IsSneaking() ? 55.0 : 80.0)};
        MoveModel(*job, *node, AttractAt({job->start.x, job->start.y, job->start.z}, body, job->t / job->length),
            Pose::Identity());
        job->moved = true;
        return;
    }
    const bool low = job->crouched || player.IsSneaking();
    if (!job->taken && std::hypot(at.x - job->stood.x, at.y - job->stood.y) > 30.0) {
        Finish(&player, "walked off");
        return;
    }

    job->t += dt;
    const auto now = Timeline(job->t, job->crouch);
    if (now.phase == Phase::Done) { Take(*job); End(&player); return; }
    if (now.phase == Phase::Return) Take(*job);

    // Where the hand is bound: the item, then on to the hip.
    const double heading = player.data.angle.z, side = job->side;
    const double hipHeight = low ? 48.0 : 68.0;
    const Vec hip = Vec{at.x, at.y, at.z + hipHeight} + Pose::Right(heading) * (side * 13.0) + Pose::Forward(heading) * 5.0;
    const Vec item{job->start.x, job->start.y, job->start.z};
    Vec goal = item + (hip - item) * now.travel;
    goal.z += std::sin(now.travel * std::numbers::pi) * 8.0;

    TakePose pose;
    pose.arm = now.arm;
    pose.side = job->side;
    pose.x = goal.x;
    pose.y = goal.y;
    pose.z = goal.z;
    pose.travel = now.travel;
    pose.curl = now.curl;
    pose.under = job->under;
    pose.fingers = job->grip.fingers;
    pose.palm = job->grip.palm;
    pose.toward = std::atan2(item.x - at.x, item.y - at.y);
    pose.twist = std::clamp(std::remainder(pose.toward - heading, 2.0 * std::numbers::pi), -1.0, 1.0) * (1.0 - now.travel) *
        (low ? 0.5 : 1.0);  // crouched, a full twist on top of the squat looks like crawling
    pose.lean = BendFor(item.z - at.z, low) * wanted.bend;
    SetTakePose(pose);

    // The model comes to the hand as it arrives, and rides it from there.
    const double pull = Grab::Pull(job->t, job->crouch);
    if (job->taken || !ref || pull <= 0 || now.phase == Phase::Return) return;
    const auto hand = TakingHand();
    auto* node = Model(*ref);
    if (!hand.known || !node) return;
    const Vec wrist = job->wrist ? Ahead(hand.wrist, *job->wrist, 6.0) : hand.wrist;
    job->wrist = hand.wrist;
    const Vec palm = wrist + hand.fingers * 6.0 + hand.palm * job->under;
    const Pose::HandWays ways{hand.fingers, hand.palm};
    // It comes in to the palm as it lay; once the fingers close it is part of the hand.
    Vec middle = item + (palm - item) * pull;
    Pose::Mat turn = Pose::Identity();
    if (job->anchor) {
        const auto held = HeldAt(*job->anchor, wrist, ways);
        middle = held.middle;
        turn = held.turn;
    } else if (now.phase == Phase::Carry) {
        job->anchor = Anchor{ways, middle - wrist, turn};
        spdlog::info("Grab: anchored in the palm");
    }
    if (job->moved && !job->told && now.phase == Phase::Carry && now.travel > 0.3) {
        job->told = true;
        const auto& is = node->world.translate;
        const double drift = std::hypot(is.x - job->placed.x, is.y - job->placed.y, is.z - job->placed.z);
        spdlog::info("Grab: model {} ({:.1f} off where it was put), {} physics parts set aside",
            drift < 2.0 ? "rode the hand" : "was moved back", drift, job->physics.size());
    }
    if (!job->measured && now.phase == Phase::Grip) {
        job->measured = true;
        const Vec short_by = palm - item;
        spdlog::info("Grab: hand {:.0f} from where it lay at the grip", std::hypot(short_by.x, short_by.y, short_by.z));
    }
    if (!job->moved) SetAside(*job, *node);
    MoveModel(*job, *node, middle, turn);
    job->placed = node->world.translate;
    job->moved = true;
}

void ResetGrab() {
    // A load: what was in hand belongs to the game being left.
    if (job) GiveBack(*job);
    job.reset();
    SetTakePose({});
    watch = {};
}
}
