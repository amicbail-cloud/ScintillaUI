#include "PluginState.h"
#include "Grab.h"
#include "GrabCore.h"
#include "Pose.h"
#include "Select.h"
#include "Movement.h"
#include "Live.h"
#include "InspectCore.h"
#include "Cover.h"
#include "TakeCover.h"
#include "LockOn.h"
#include "Damage.h"
#include "Spot.h"
#include "EnemyCard.h"
#include <tuple>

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
    // Looking it over, in place of picking it up.
    bool inspect = false;
    int doing = 0;                  // 0 out and held, 1 on the way back, 2 into the pack
    bool reaching = true;           // the hand goes to it; past the arm it comes to the hand
    bool equip = false;             // put on once it is in the pack
    unsigned wasButtons = 0xFFFF;   // so a button already down does nothing
    Scintilla::Inspect::Turned view;
    bool gun = false, pistol = false;     // a gun is held rather than floated
    Scintilla::Inspect::GunTurn turning;  // how they have it turned
    double ready = 0;                     // how far it is turned and raised from where the animation has it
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

// A gun looked over is held as any gun of theirs is: they are lent a copy of it, mods and all, and draw it, so the
// game's own animation has their arms. The copy is taken away again, and what they had out comes back. The one lying in
// the world is only hidden, so nothing is taken from anyone until they keep it.
struct Lent {
    RE::TESBoundObject* object = nullptr;
    RE::BSTSmartPointer<RE::ExtraDataList> extra;
    const RE::TBO_InstanceData* instance = nullptr;
    RE::TESBoundObject* before = nullptr;  // what they had equipped
    const RE::TBO_InstanceData* beforeInstance = nullptr;
    bool drawn = false;                     // and whether it was out
    RE::NiPointer<RE::NiAVObject> hidden;
};
std::optional<Lent> lent;

struct Stack {
    std::uint32_t index = 0;
    RE::BSTSmartPointer<RE::TBO_InstanceData> data;
};

// The stack in their pack holding a given one of a thing: by its own extra data, or failing that by its instance data.
std::optional<Stack> StackOf(RE::PlayerCharacter& player, const RE::TESBoundObject* object,
    const RE::ExtraDataList* extra, const RE::TBO_InstanceData* instance, const RE::ExtraDataList* not_this = nullptr) {
    auto* list = player.inventoryList;
    if (!list) return std::nullopt;
    std::optional<Stack> found;
    RE::BSAutoReadLock lock{list->rwLock};
    for (const auto& item : list->data) {
        if (item.object != object) continue;
        std::uint32_t i = 0;
        for (auto* one = item.stackData.get(); one; one = one->nextStack.get(), ++i) {
            if (not_this && one->extra.get() == not_this) continue;
            const auto* with = one->extra ? one->extra->GetByType<RE::ExtraInstanceData>() : nullptr;
            const auto data = with ? with->data : nullptr;
            if (extra && one->extra.get() == extra) return Stack{ i, data };
            if (!found && data.get() == instance) found = Stack{ i, data };
        }
    }
    return found;
}

// What they have equipped, and its instance data.
std::pair<RE::TESBoundObject*, const RE::TBO_InstanceData*> Wielded(RE::PlayerCharacter& player) {
    auto* process = player.currentProcess;
    auto* middleHigh = process ? process->middleHigh : nullptr;
    if (!middleHigh) return {};
    RE::BSAutoLock lock{middleHigh->equippedItemsLock};
    for (auto& equipped : middleHigh->equippedItems) {
        auto* object = equipped.item.object ? equipped.item.object->As<RE::TESObjectWEAP>() : nullptr;
        if (object && equipped.equipIndex.index == 0) return {object, equipped.item.instanceData.get()};
    }
    return {};
}

bool PutOn(RE::PlayerCharacter& player, RE::TESBoundObject* object, const Stack& stack) {
    auto* manager = RE::ActorEquipManager::GetSingleton();
    if (!manager) return false;
    const RE::BGSObjectInstance instance{ object, stack.data.get() };
    return manager->EquipObject(&player, instance, stack.index, 1, nullptr, false, false, true, true, false);
}

bool Gun(RE::TESObjectREFR& ref) {
    auto* base = ref.GetObjectReference();
    auto* weapon = base ? base->As<RE::TESObjectWEAP>() : nullptr;
    if (!weapon || weapon->weaponData.type.get() != RE::WEAPON_TYPE::kGun) return false;
    // Something a quest is keeping track of is not copied.
    const auto* extra = ref.extraList.get();
    return !extra || !extra->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray);
}

bool Lend(RE::PlayerCharacter& player, RE::TESObjectREFR& ref) {
    auto* object = ref.GetObjectReference();
    if (!object) return false;
    Lent l;
    l.object = object;
    l.drawn = player.GetWeaponMagicDrawn();
    std::tie(l.before, l.beforeInstance) = Wielded(player);
    if (const auto* own = ref.extraList.get()) {
        l.extra = RE::BSTSmartPointer<RE::ExtraDataList>{ new RE::ExtraDataList() };
        l.extra->CopyList(own);
        // What says where it lies and whose it is stays with the one in the world.
        for (const auto type : {RE::EXTRA_DATA_TYPE::kOwnership, RE::EXTRA_DATA_TYPE::kCount,
                 RE::EXTRA_DATA_TYPE::kReferenceHandle, RE::EXTRA_DATA_TYPE::kStartingPosition,
                 RE::EXTRA_DATA_TYPE::kEncounterZone, RE::EXTRA_DATA_TYPE::kPersistentCell,
                 RE::EXTRA_DATA_TYPE::kEnableStateParent, RE::EXTRA_DATA_TYPE::kPromotedRef,
                 RE::EXTRA_DATA_TYPE::kLocation})
            if (l.extra->HasType(type)) l.extra->RemoveExtra(type);
        if (const auto* with = l.extra->GetByType<RE::ExtraInstanceData>()) l.instance = with->data.get();
    }
    player.AddObjectToContainer(object, l.extra, 1, nullptr, RE::ITEM_REMOVE_REASON::kNone);
    const auto stack = StackOf(player, object, l.extra.get(), l.instance);
    if (!stack) {
        spdlog::warn("Inspect: the copy of the gun did not reach the pack");
        return false;
    }
    lent = l;
    if (!PutOn(player, object, *stack)) spdlog::warn("Inspect: the gun could not be equipped");
    player.DrawWeaponMagicHands(true);
    return true;
}

// Takes the copy back and puts things as they were. Safe to call with nothing lent.
void GiveBackGun() {
    SetGunPose({});
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!lent || !player) return;
    const Lent l = *lent;
    lent.reset();
    if (l.hidden) l.hidden->SetAppCulled(false);
    if (l.before)
        if (const auto had = StackOf(*player, l.before, nullptr, l.beforeInstance, l.extra.get()))
            PutOn(*player, l.before, *had);
    if (const auto stack = StackOf(*player, l.object, l.extra.get(), l.instance)) {
        RE::TESObjectREFR::RemoveItemData data{ l.object, 1 };
        data.stackData.push_back(stack->index);
        player->RemoveItem(data);
    } else
        spdlog::warn("Inspect: the copy of the gun was not found to take back");
    player->DrawWeaponMagicHands(l.drawn);
    spdlog::info("Inspect: gun handed back");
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

// The controller is ours while something is being looked over, and for as long after as a button is still down.
constexpr unsigned kHeldBack = 0xFFFF & ~0x0030U;  // all but Start and Back, so the game can still be paused
constexpr unsigned kPadA = 0x1000, kPadB = 0x2000, kPadX = 0x4000, kPadY = 0x8000;
Scintilla::Inspect::Gate gate;
bool onOffer = false;
RE::ObjectRefHandle pressedOn;  // what was on offer when the button went down
bool releasing = false;
std::optional<InspectView> looked;
std::string hintSent = "null";
struct Equip {
    RE::TESBoundObject* object = nullptr;
    RE::BSTSmartPointer<RE::TBO_InstanceData> instance;
    double wait = 0;
};
std::optional<Equip> toEquip;

void Hint(const std::string& text) {
    if (text == hintSent && text == "null") return;
    if (!domReady || !ViewValid()) return;
    const bool gone = text == "null";
    if (!gone) api->Show(g_view);
    if (text != hintSent) api->InteropCall(g_view, "hudInspect", text.c_str());
    hintSent = text;
    if (gone && !MarkerShowing() && !DamageShowing() && !CirclesShowing() && !SpotsShowing() && !EnemyCardShowing())
        api->Hide(g_view);
}

std::string Quoted(std::string_view text) {
    std::string out{"\""};
    for (const char c : text) {
        if (c == '"' || c == '\\') out += '\\';
        if (static_cast<unsigned char>(c) >= 0x20) out += c;
    }
    return out + '"';
}

void End(RE::PlayerCharacter* player) {
    if (!job) return;
    GiveBack(*job);
    if (job->crouched && player) Crouch(*player, false);
    ReportArm(job->id);
    SetTakePose({});
    if (job->gun) GiveBackGun();
    if (job->inspect) {
        releasing = true;
        looked.reset();
        Hint("null");
    }
    job.reset();
}

// Looking is given up: the thing goes back where it lay.
void Drop(RE::PlayerCharacter* player, const char* why) {
    spdlog::info("Inspect: {:08X} put back ({})", job->id, why);
    PutBack(*job);
    End(player);
}

void Finish(RE::PlayerCharacter* player, const char* why) {
    if (!job) return;
    if (job->inspect) { Drop(player, why); return; }
    spdlog::info("Grab: finished early ({})", why);
    if (!job->rest) Take(*job);
    End(player);
}

// How far a thing's middle stands off the palm: half its size the way the palm faces, from the bounds of its base
// object, as it lies.
double PalmGap(RE::TESObjectREFR& ref, const RE::NiAVObject& node, Vec palm, double most = 12.0) {
    const auto* bound = ref.GetObjectReference();
    if (!bound) return 3.0;
    const auto& low = bound->boundData.boundMin;
    const auto& high = bound->boundData.boundMax;
    const double scale = node.world.scale * 0.5;
    const Vec half{(high.x - low.x) * scale, (high.y - low.y) * scale, (high.z - low.z) * scale};
    Pose::Mat rotate{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) rotate[i][j] = node.world.rotate.entry[i][j];
    return 1.5 + std::clamp(Pose::Extent(rotate, RotationsTransposed(), half, palm), 0.5, most);
}

// How far from its middle the furthest corner of a thing is, from the bounds of its base object.
double HalfSpan(RE::TESObjectREFR& ref, const RE::NiAVObject& node) {
    const auto* bound = ref.GetObjectReference();
    if (!bound) return 8.0;
    const auto& low = bound->boundData.boundMin;
    const auto& high = bound->boundData.boundMax;
    return std::hypot(static_cast<double>(high.x - low.x), static_cast<double>(high.y - low.y),
               static_cast<double>(high.z - low.z)) * node.world.scale * 0.5;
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
    if (flat > kRestFlat + kRestSlack || height > kReachUp || height < -kReachDown || std::abs(angle) > kFront) {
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

// Loose things that can be held up: not containers, bodies, doors or furniture.
bool Loose(RE::TESObjectREFR& ref) {
    const auto* base = ref.GetObjectReference();
    if (!base || ref.IsDisabled() || ref.IsDeleted()) return false;
    using Form = RE::ENUM_FORM_ID;
    switch (base->GetFormType()) {
        case Form::kKEYM: case Form::kNOTE: case Form::kAMMO: case Form::kALCH: case Form::kWEAP:
        case Form::kBOOK: case Form::kMISC:  // not clothes or armour: there is no holding those up
            return true;
        default:
            return false;
    }
}

bool Equippable(const RE::TESBoundObject& object) {
    const auto type = object.GetFormType();
    return type == RE::ENUM_FORM_ID::kWEAP || type == RE::ENUM_FORM_ID::kALCH;
}

// How many are lying there as one thing, as a pile of rounds does.
std::int32_t CountOf(RE::TESObjectREFR& ref) {
    const auto* list = ref.extraList.get();
    const auto* extra = list ? list->GetByType(RE::EXTRA_DATA_TYPE::kCount) : nullptr;
    if (!extra) return 1;
    // The count sits straight after what every extra datum starts with.
    const auto count = *reinterpret_cast<const std::int16_t*>(reinterpret_cast<const std::byte*>(extra) + 0x18);
    return std::max<std::int32_t>(count, 1);
}

// A quiet moment: nobody to fight, on their feet, nothing else asked of the arms.
bool CanInspect(RE::PlayerCharacter& player, const Scintilla::Live::PadAim& pad) {
    return wanted.inspect && ThirdPerson() && player.lifeState == 0 && player.knockState == 0 && !player.IsSwimming() &&
        player.interactingState == static_cast<RE::INTERACTING_STATE>(0) && !player.inSyncAnim &&
        !RE::PowerArmor::ActorInPowerArmor(player) && !player.IsInCombat() && !InCover() && !Anchored() &&
        !FacingForAction() && !(player.GetWeaponMagicDrawn() && (pad.aim || pad.attack));
}

void BeginInspect(RE::PlayerCharacter& player, RE::TESObjectREFR& ref) {
    const auto* node = Model(ref);
    if (!node) return;
    const auto& at = player.data.location;
    const RE::NiPoint3 middle = node->worldBound.center;
    const double dx = middle.x - at.x, dy = middle.y - at.y;
    const auto weapon = player.weaponState;
    const bool gun = wanted.holdGuns && Gun(ref) &&
        (weapon == RE::WEAPON_STATE::kSheathed || weapon == RE::WEAPON_STATE::kDrawn);
    // A gun is swapped for whatever they hold, so it needs no hand free.
    const Hand hand = gun ? Hand::Right : Choose(InHand(player), wanted.needFreeHand, 10.0);  // the right when both are
    if (hand == Hand::None) { NoHands(); return; }

    const bool down = job && job->crouched;
    if (job) {
        job->crouched = false;
        Finish(&player, "another was looked at");
    }
    FaceView(player);  // so the camera is over their shoulder
    const double heading = player.data.angle.z;
    const double flat = std::hypot(dx, dy), height = middle.z - at.z;
    const double angle = std::remainder(std::atan2(dx, dy) - heading, 2.0 * std::numbers::pi);

    Job j;
    j.inspect = true;
    j.crouched = down;
    j.stood = at;
    j.ref = ref.GetHandle();
    j.id = ref.GetFormID();
    j.object = ref.GetObjectReference();
    j.count = CountOf(ref);
    j.side = hand == Hand::Left ? -1 : 1;
    j.reaching = Reachable(flat, height, angle, wanted.reach);
    j.crouch = !gun && j.reaching && height < kFloor && !player.IsSneaking() && !down;
    j.home = node->local.translate;
    j.turned = node->local.rotate;
    j.offset = {middle.x - node->world.translate.x, middle.y - node->world.translate.y,
        middle.z - node->world.translate.z};
    j.start = middle;
    const bool lying = LyingFlat(ref, *node);
    j.grip = GripFor(ShoulderAt(at, heading, j.side, j.crouch || down || player.IsSneaking()), {middle.x, middle.y, middle.z},
        Pose::Forward(heading), Pose::Right(heading) * static_cast<double>(j.side), lying);
    j.under = PalmGap(ref, *node, {0, 0, 1});
    if (lying) j.view.tilt = 0.7;  // tipped to face the camera
    if (gun) {
        auto* model = ref.Get3D();
        if (Lend(player, ref)) {
            j.gun = true;
            lent->hidden = RE::NiPointer<RE::NiAVObject>{ model };
            if (model) model->SetAppCulled(true);
            const auto traits = Scintilla::Live::HeldTraits();
            j.pistol = traits.pistol && !traits.rifle;
        }
    }
    job = j;
    if (j.crouch) {
        Crouch(player, true);
        job->crouched = true;
    }
    Scintilla::Live::SetPadAway(true);
    HoldBack(kHeldBack, true);
    spdlog::info("Inspect: {:08X} '{}' x{}, {:.0f} off, {:.0f} up, {}", j.id, ref.GetDisplayFullName(), j.count, flat,
        height, j.reaching ? "reached for" : "brought to the hand");
}

// Where a point in the world is on the screen, as shares of it.
std::optional<std::pair<double, double>> OnScreen(const RE::NiPoint3& p) {
    const auto* view = RE::Main::WorldRootCamera();
    if (!view) return std::nullopt;
    const auto row = [&](int i) {
        const auto& m = view->worldToCam;
        return m[i][0] * p.x + m[i][1] * p.y + m[i][2] * p.z + m[i][3];
    };
    const double w = row(3);
    if (w < 5.0) return std::nullopt;
    const double x = (row(0) / w + 1.0) / 2.0, y = (1.0 - row(1) / w) / 2.0;
    if (x < 0 || x > 1 || y < 0 || y > 1) return std::nullopt;
    return std::pair{x, y};
}

// A loose item on offer: a tap of the action button takes it, as ever, and holding it looks the item over.
void OfferStep(RE::PlayerCharacter& player, float delta, bool menu) {
    onOffer = false;
    if (job && job->inspect) return;
    const auto pad = Scintilla::Live::ReadPadRaw();
    if (releasing) {
        const unsigned still = pad.buttons & (kPadA | kPadB | kPadX | kPadY);
        HoldBack(still, false);
        if (still) {
            Scintilla::Live::SetPadAway(true);
            return;
        }
        releasing = false;
        Scintilla::Live::SetPadAway(false);
        gate.Reset();
    }
    if (menu) {
        Hint("null");
        gate.Reset();
        HoldBack(0, false);
        return;
    }
    RE::NiPointer<RE::TESObjectREFR> offered;
    // Only where the button can be kept from the game, or it would pick the thing up as well.
    if (StickHeldBack() && CanInspect(player, pad) && !(job && !job->rest) && PromptInReach(player)) offered = PromptTarget();
    if (offered && (!Loose(*offered) || !Model(*offered))) offered.reset();
    const auto seen = gate.Step((pad.buttons & kPadA) != 0, static_cast<bool>(offered),
        std::clamp<double>(delta, 0.0, 0.1));
    onOffer = static_cast<bool>(offered) && seen.keep;
    // Under an item close enough to be picked up, how to look it over, for those who want telling.
    const auto* node = offered && wanted.inspectHint ? Model(*offered) : nullptr;
    const auto on = node ? OnScreen(node->worldBound.center) : std::nullopt;
    if (on) Hint(std::format("{{\"x\":{:.3f},\"y\":{:.3f}}}", on->first, on->second));
    else Hint("null");
    if ((pad.buttons & kPadA) == 0) pressedOn = offered ? offered->GetHandle() : RE::ObjectRefHandle{};
    HoldBack(seen.keep ? kPadA : 0, false);
    if (seen.tapped) Tap(kPadA);
    if (seen.held && offered && offered->GetHandle() == pressedOn) {
        BeginInspect(player, *offered);
        if (job && job->inspect) job->wasButtons = pad.buttons;
    }
}

// Into the pack, by the same door as the action button, so what should happen on taking it does.
void Keep(RE::PlayerCharacter& player, Job& j) {
    PutBack(j);
    GiveBack(j);
    const auto ref = j.ref.get();
    if (!ref || ref->IsDisabled() || ref->IsDeleted()) return;
    RE::BSTSmartPointer<RE::TBO_InstanceData> instance;
    if (const auto* list = ref->extraList.get())
        if (const auto* extra = list->GetByType<RE::ExtraInstanceData>()) instance = extra->data;
    taking = true;
    const bool done = ref->ActivateRef(&player, nullptr, j.count, false, false, false);
    taking = false;
    spdlog::info("Inspect: {:08X} {}", j.id, done ? "kept" : "not taken by the game");
    if (done && j.equip && j.object) toEquip = Equip{ j.object, instance, 0.2 };
}

void EquipStep(RE::PlayerCharacter& player, float delta) {
    if (!toEquip || (toEquip->wait -= std::clamp<double>(delta, 0.0, 0.1)) > 0) return;
    const auto next = *toEquip;
    toEquip.reset();
    auto* manager = RE::ActorEquipManager::GetSingleton();
    auto* list = player.inventoryList;
    if (!manager || !list) return;
    std::int32_t stack = -1;
    RE::BSTSmartPointer<RE::TBO_InstanceData> data;
    {
        RE::BSAutoReadLock lock{list->rwLock};
        for (const auto& item : list->data) {
            if (item.object != next.object) continue;
            std::int32_t i = 0;
            for (auto* one = item.stackData.get(); one; one = one->nextStack.get(), ++i) {
                const auto* extra = one->extra ? one->extra->GetByType<RE::ExtraInstanceData>() : nullptr;
                const bool same = extra && extra->data.get() == next.instance.get();
                if (stack < 0 || same) {
                    stack = i;
                    data = extra ? extra->data : nullptr;
                }
                if (same) break;
            }
        }
    }
    if (stack < 0) {
        spdlog::info("Inspect: nothing in the pack to put on");
        return;
    }
    const RE::BGSObjectInstance instance{ next.object, data.get() };
    const bool on = manager->EquipObject(&player, instance, static_cast<std::uint32_t>(stack), 1, nullptr, false, false,
        true, true, false);
    spdlog::info("Inspect: {} (stack {})", on ? "put on" : "could not be put on", stack);
}

// A gun held to be looked over: out it comes, they turn it about as the stick says, and it goes back or is kept.
void HeldGunStep(RE::PlayerCharacter& player, Job& j, const Scintilla::Live::PadAim& pad, unsigned pressed, double dt) {
    namespace In = Scintilla::Inspect;
    const auto ref = j.ref.get();
    j.t += dt;
    const bool out = player.weaponState == RE::WEAPON_STATE::kDrawn && lent && Wielded(player).first == lent->object;
    if (j.doing == 0) {
        // The weapon they had may still count as out while the swap starts.
        if (j.t > 0.6 && out) j.ready = std::min(1.0, j.ready + dt / 0.5);
        else if (j.t > 0.9 && j.t - dt <= 0.9) player.DrawWeaponMagicHands(true);
        if (j.ready <= 0 && j.t > 4.0) { Drop(&player, "the gun did not come out"); return; }
        if (pressed & kPadB)
            j.doing = 1;
        else if (j.ready >= 1 && (pressed & (kPadA | kPadX))) {
            j.equip = (pressed & kPadX) != 0;
            j.doing = 2;
        }
        j.view.Step(0, 0, pad.attack, pad.trigger, dt);  // nearer and farther only
        j.turning.Step(pad.x, pad.y, dt);
    } else {
        j.ready = std::max(0.0, j.ready - dt / 0.45);
        if (j.ready <= 0) {
            const bool keep = j.doing == 2;
            GiveBackGun();
            j.gun = false;
            if (keep) Keep(player, j);
            End(&player);
            return;
        }
    }
    const double s = In::Ease(j.ready);
    // Held where a floating item would be, and seen by the same camera.
    const auto& at = player.data.location;
    const double heading = player.data.angle.z;
    const Vec spot = Vec{at.x, at.y, at.z + (player.IsSneaking() ? In::kHoldLow : In::kHoldUp)} +
        Pose::Forward(heading) * In::kHoldAhead + Pose::Right(heading) * In::kHoldRight;
    SetGunPose({s, j.turning.roll, j.turning.tip, j.pistol, spot});

    InspectView view;
    view.x = view.hx = static_cast<float>(spot.x);
    view.y = view.hy = static_cast<float>(spot.y);
    view.z = view.hz = static_cast<float>(spot.z);
    view.heading = heading;
    view.right = wanted.camera.right;
    view.back = wanted.camera.back;
    view.up = wanted.camera.up;
    view.tilt = wanted.camera.tilt;
    view.blend = j.doing == 0 ? In::Ease(j.t / 0.6) : std::min(In::Ease(j.t / 0.6), s);
    view.zoom = j.view.zoom;
    looked = view;

    if (ref && j.doing == 0 && j.ready >= 1)
        Hint(std::format("{{\"held\":{},\"equip\":true}}", Quoted(ref->GetDisplayFullName())));
    else
        Hint("null");
}

// The item in the hand, once per update.
void InspectStep(RE::PlayerCharacter& player, float delta, bool menu) {
    namespace In = Scintilla::Inspect;
    auto& j = *job;
    const auto ref = j.ref.get();
    if (!ref || ref->IsDisabled() || ref->IsDeleted()) { End(&player); return; }
    const auto& at = player.data.location;
    if (menu) { Drop(&player, "a menu opened"); return; }
    if (!ThirdPerson() || player.lifeState != 0 || player.knockState != 0 || RE::PowerArmor::ActorInPowerArmor(player)) {
        Drop(&player, "interrupted");
        return;
    }
    if (player.IsInCombat()) { Drop(&player, "a fight started"); return; }
    if (std::hypot(at.x - j.stood.x, at.y - j.stood.y) > 60.0) { Drop(&player, "moved off"); return; }
    if (j.gun) {
        const auto stick = Scintilla::Live::ReadPadRaw();
        const unsigned down = stick.buttons & ~j.wasButtons;
        j.wasButtons = stick.buttons;
        Scintilla::Live::SetPadAway(true);
        HoldBack(kHeldBack, true);
        HeldGunStep(player, j, stick, down, std::clamp<double>(delta, 0.0, 0.05));
        return;
    }
    auto* node = Model(*ref);
    if (!node) { Drop(&player, "its model is gone"); return; }

    const double dt = std::clamp<double>(delta, 0.0, 0.05);
    const auto pad = Scintilla::Live::ReadPadRaw();
    const unsigned pressed = pad.buttons & ~j.wasButtons;
    j.wasButtons = pad.buttons;
    Scintilla::Live::SetPadAway(true);
    HoldBack(kHeldBack, true);
    const double from = In::HeldFrom(j.crouch, j.reaching);
    j.t += dt * (j.doing == 0 && j.t >= from ? 1.0 : wanted.speed);
    const bool held = j.doing == 0 && j.t >= from;
    if (j.doing == 0) {
        if (pressed & kPadB) {
            j.doing = 1;
            j.t = std::max(0.0, from - j.t);
        } else if (held && (pressed & (kPadA | kPadX))) {
            j.equip = (pressed & kPadX) != 0 && j.object && Equippable(*j.object);
            j.doing = 2;
            j.t = 0;
        }
        j.view.Step(pad.x, pad.y, pad.attack, pad.trigger, dt);
    }
    const In::Pose now = j.doing == 0 ? In::Out(j.t, j.crouch, j.reaching) :
        j.doing == 1 ? In::Back(j.t, j.crouch, j.reaching) : In::Away(j.t);
    if (now.done) {
        if (j.doing == 2) Keep(player, j);
        else PutBack(j);
        End(&player);
        return;
    }
    // Stood up with it, and down again to put it back.
    if (j.crouched) Crouch(player, j.doing == 0 ? now.lift < 0.05 : j.doing == 1);

    const double heading = player.data.angle.z, side = j.side;
    const bool low = player.IsSneaking();
    const Vec up{0, 0, 1}, forward = Pose::Forward(heading), right = Pose::Right(heading);
    const double across = j.side > 0 ? In::kHoldRight : 4.0;
    const Vec feet{at.x, at.y, at.z};
    const Vec hold = feet + forward * In::kHoldAhead + right * across + up * (low ? In::kHoldLow : In::kHoldUp);
    const Vec hip = feet + right * (side * 13.0) + forward * 5.0 + up * (low ? 48.0 : 68.0);
    const Vec item{j.start.x, j.start.y, j.start.z};
    Vec goal = item + (hold - item) * now.lift;
    if (now.stow > 0) goal = hold + (hip - hold) * now.stow;

    // The hand takes hold as the reach brings it, then turns over to carry the thing palm up.
    const Vec fingers = Pose::Unit(j.grip.fingers * (1.0 - now.lift) + Pose::Unit(forward - right * (0.25 * side)) * now.lift,
        forward);
    double over = Pose::AngleAbout(fingers, j.grip.palm, up);
    if (std::abs(over) > 2.8) over = side * std::numbers::pi;  // turned the way a forearm turns
    const Vec palm = Pose::Apply(Pose::AboutAxis(fingers, over * now.lift), Pose::Unit(Pose::Flat(j.grip.palm, fingers), up));

    TakePose pose;
    pose.arm = now.arm;
    pose.side = j.side;
    pose.x = goal.x;
    pose.y = goal.y;
    pose.z = goal.z;
    pose.travel = now.stow;
    pose.curl = now.curl * (1.0 - 0.75 * now.lift * (1.0 - now.stow));  // held up, the hand is open under it
    pose.under = j.under;
    pose.fingers = fingers;
    pose.palm = palm;
    pose.toward = std::atan2(item.x - at.x, item.y - at.y);
    pose.twist = std::clamp(std::remainder(pose.toward - heading, 2.0 * std::numbers::pi), -1.0, 1.0) * (1.0 - now.lift) *
        (low ? 0.5 : 1.0);
    pose.lean = BendFor(item.z - at.z, low) * wanted.bend * (1.0 - now.lift);
    SetTakePose(pose);

    // The model stays where it lies until the fingers close, and rides the hand from there.
    const double out = j.doing == 1 ? from - j.t : j.t;
    double pull = 1;
    if (j.doing != 2)
        pull = j.reaching ? In::Ease((out - (j.crouch ? In::kCrouch : 0.0) - In::kReach * 0.7) /
                                (In::kReach * 0.3 + In::kGrip))
                          : now.lift;
    Vec middle = item;
    // Held up to be looked at, it hangs in the air above the open hand.
    const double rise = In::Float(HalfSpan(*ref, *node), j.under) * now.lift * (1.0 - now.stow);
    if (const auto hand = TakingHand(); hand.known) {
        const Vec wrist = j.wrist ? Ahead(hand.wrist, *j.wrist, 6.0) : hand.wrist;
        j.wrist = hand.wrist;
        // Turned another way it stands further off the palm, or nearer: kept resting on it rather than through it.
        if (j.moved && now.lift > 0) j.under += (PalmGap(*ref, *node, hand.palm, 30.0) - j.under) * (1 - std::exp(-12 * dt));
        middle = item + (wrist + hand.fingers * 6.0 + hand.palm * j.under + up * rise - item) * pull;
    }
    if (pull > 0 || j.moved) {
        if (!j.moved) SetAside(j, *node);
        const Pose::Mat turn = Pose::Multiply(Pose::AboutAxis(up, j.view.spin * pull),
            Pose::AboutAxis(right, j.view.tilt * pull));
        MoveModel(j, *node, middle, turn);
        j.moved = true;
    }

    InspectView view;
    view.x = static_cast<float>(middle.x);
    view.y = static_cast<float>(middle.y);
    view.z = static_cast<float>(middle.z);
    view.hx = static_cast<float>(hold.x);
    view.hy = static_cast<float>(hold.y);
    view.hz = static_cast<float>(hold.z + rise);  // and the camera goes up with it
    view.heading = heading;
    view.right = wanted.camera.right + (j.side > 0 ? 0.0 : In::kHoldRight - 4.0);
    view.back = wanted.camera.back;
    view.up = wanted.camera.up;
    view.tilt = wanted.camera.tilt;
    view.blend = now.lift * (1.0 - now.stow);
    view.zoom = j.view.zoom;
    looked = view;

    if (held && j.doing == 0)
        Hint(std::format("{{\"held\":{},\"equip\":{}}}", Quoted(ref->GetDisplayFullName()),
            j.object && Equippable(*j.object) ? "true" : "false"));
    else
        Hint("null");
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

bool HandCanReach(RE::PlayerCharacter& player, RE::TESObjectREFR& ref, double scale, bool offered) {
    const auto spot = Spot(player, ref);
    if (!spot) return true;  // nothing to judge by: left to the game
    const auto& at = player.data.location;
    return LootReach(std::hypot(spot->at.x - at.x, spot->at.y - at.y), spot->at.z - at.z, scale, offered);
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
bool Inspecting() { return job && job->inspect; }
bool ItemOnOffer() { return onOffer; }
bool InspectShowing() { return hintSent != "null"; }
std::optional<InspectView> InspectCamera() { return looked; }

void EndInspect() {
    if (job && job->inspect) Drop(RE::PlayerCharacter::GetSingleton(), "a menu opened");
    releasing = false;
    gate.Reset();
    Scintilla::Live::SetPadAway(false);
    HoldBack(0, false);
    Hint("null");
}

void GrabStep(RE::PlayerCharacter& player, float delta, bool menu) {
    WatchStep(player, delta, menu);
    EquipStep(player, delta);
    OfferStep(player, delta, menu);
    if (!job) return;
    if (job->inspect) { InspectStep(player, delta, menu); return; }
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
    // A load: what was in hand belongs to the game being left, a lent gun among it.
    if (job) GiveBack(*job);
    if (lent && lent->hidden) lent->hidden->SetAppCulled(false);
    lent.reset();
    SetGunPose({});
    job.reset();
    SetTakePose({});
    watch = {};
    looked.reset();
    toEquip.reset();
    gate.Reset();
    onOffer = false;
    releasing = false;
    Scintilla::Live::SetPadAway(false);
    HoldBack(0, false);
    hintSent = "null";
}
}
