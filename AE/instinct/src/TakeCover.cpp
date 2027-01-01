#include "PluginState.h"
#include "TakeCover.h"
#include "TakeCoverCore.h"
#include "Cover.h"
#include "Live.h"
#include "LockOn.h"
#include "Pose.h"

// The player carries a keyword, AnimArchetypePlayer, which gives them their own set of animations. Taken off, they are
// given the set everyone else uses, cover and all. The game's own script function does the change, so it is the game
// that loads the animations.
namespace Scintilla::Plugin {
namespace {
namespace TC = Scintilla::TakeCover;

constexpr std::uint32_t kPlayerTag = 0x0006B508;  // AnimArchetypePlayer
constexpr std::uint32_t kPlayerBase = 0x00000007;

RE::BSScript::IVirtualMachine* machine = nullptr;
bool wanted = true, hadTag = false;
int facingChoice = 0;

TC::Machine steps;
TC::Found found;
int side = 1;
bool crouched = false, stickFree = false, aimWas = false, fireWas = false, taken = false;
double quiet = 0;              // how long to take no notice of the crouch changing, after changing it here
double checkTag = -1;          // until looking again that the tag is back
bool calledBack = false;
RE::NiPoint3 entry;

RE::BGSKeyword* Tag() {
    auto* form = RE::TESForm::GetFormByID(kPlayerTag);
    return form ? form->As<RE::BGSKeyword>() : nullptr;
}
RE::TESNPC* Base() {
    auto* form = RE::TESForm::GetFormByID(kPlayerBase);
    return form ? form->As<RE::TESNPC>() : nullptr;
}
bool OnBase() {
    auto* npc = Base();
    auto* tag = Tag();
    return npc && tag && static_cast<RE::BGSKeywordForm*>(npc)->HasKeyword(tag);
}
bool Tagged(RE::PlayerCharacter& player) {
    auto* tag = Tag();
    return tag && (player.HasKeywordHelper(tag, nullptr) || OnBase());
}

// The library lists the game's two CreateObject functions in the wrong order for the compiler used here, so its plain
// call lands on the one that also takes a list of properties, and the game crashes. The plain one is entry 0x17, which is
// where the script extender has it too.
bool NewObject(const RE::BSFixedString& type, RE::BSTSmartPointer<RE::BSScript::Object>& object) {
    using Plain = bool (*)(RE::BSScript::IVirtualMachine*, const RE::BSFixedString&,
        RE::BSTSmartPointer<RE::BSScript::Object>&);
    const auto* table = *reinterpret_cast<const std::uintptr_t* const*>(machine);
    return reinterpret_cast<Plain>(table[0x17])(machine, type, object);
}

// A script's handle on a form, made if there is none yet.
RE::BSTSmartPointer<RE::BSScript::Object> Bound(std::uint32_t type, const void* thing) {
    RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> info;
    RE::BSTSmartPointer<RE::BSScript::Object> object;
    if (!machine || !machine->GetScriptObjectType(type, info) || !info) return object;
    auto& handles = machine->GetObjectHandlePolicy();
    const auto handle = handles.GetHandleForObject(type, thing);
    if (handle == handles.EmptyHandle()) return object;
    if (!machine->FindBoundObject(handle, info->name.c_str(), false, object, false)) {
        // Said step by step, so that the log shows how far it got if the game stops here.
        spdlog::info("Take cover: making a script handle ({})", info->name.c_str());
        if (NewObject(info->name, object) && object) {
            spdlog::info("Take cover: made, binding it");
            machine->GetObjectBindPolicy().BindObject(object, handle);
            spdlog::info("Take cover: bound");
        }
    }
    return object;
}

// Actor.ChangeAnimArchetype, with no keyword to clear it. It is carried out a moment later.
bool ChangeArchetype(RE::PlayerCharacter& player, RE::BGSKeyword* keyword) {
    const auto self = Bound(static_cast<std::uint32_t>(RE::BSScript::kActor), static_cast<const void*>(&player));
    if (!self) {
        spdlog::warn("Take cover: no script handle on the player (machine {})", machine != nullptr);
        return false;
    }
    RE::BSTSmartPointer<RE::BSScript::Object> argument;
    if (keyword) {
        argument = Bound(static_cast<std::uint32_t>(RE::BSScript::kKeyword), static_cast<const void*>(keyword));
        if (!argument) {
            spdlog::warn("Take cover: no script handle on the keyword");
            return false;
        }
    }
    const RE::BSTThreadScrapFunction<bool(RE::BSScrapArray<RE::BSScript::Variable>&)> arguments =
        [argument](RE::BSScrapArray<RE::BSScript::Variable>& out) {
            const std::size_t count = 1;
            RE::BSScrapArray<RE::BSScript::Variable> one{count};
            if (argument) one.at(0) = argument;
            else one.at(0) = nullptr;
            out = std::move(one);
            return true;
        };
    const RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> none;
    return machine->DispatchMethodCall(self, RE::BSFixedString{"ChangeAnimArchetype"}, arguments, none);
}

bool Send(RE::PlayerCharacter& player, const char* event) {
    const RE::BSFixedString name{event};
    const bool accepted = player.NotifyAnimationGraphImpl(name);
    spdlog::info("Take cover: {} {}", event, accepted ? "accepted" : "refused");
    return accepted;
}

// What the game says of them, for the log: the graph's own values where it has them.
void Note(RE::PlayerCharacter& player, const char* when) {
    std::string values;
    for (const char* name : {"bIsInCover", "iSyncActorStance", "iPartialCover"}) {
        const RE::BSFixedString variable{name};
        std::int32_t number = 0;
        bool flag = false;
        if (player.GetGraphVariableImplInt(variable, number)) values += std::format(" {}={}", name, number);
        else if (player.GetGraphVariableImplBool(variable, flag)) values += std::format(" {}={}", name, flag);
    }
    auto* tag = Tag();
    spdlog::info("Take cover: {}: tag on them {}, on their base {}, crouched {}, weapon {}{}", when,
        tag && player.HasKeywordHelper(tag, nullptr), OnBase(), player.IsSneaking(),
        static_cast<int>(player.weaponState), values);
}

void Crouch(RE::PlayerCharacter& player, bool down) {
    quiet = 0.4;
    crouched = down;
    if (player.IsSneaking() == down) return;
    player.SetSneaking(down);
    static const RE::BSFixedString rise{"sneakStop"}, duck{"sneakStart"};
    player.NotifyAnimationGraphImpl(down ? duck : rise);
}

bool Down(int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; }

std::optional<double> Looking() {
    const auto* view = RE::Main::WorldRootCamera();
    if (!view) return std::nullopt;
    const double x = view->worldToCam[0][0], y = view->worldToCam[0][1];
    if (std::hypot(x, y) < 1e-5) return std::nullopt;
    return std::atan2(-y, x);
}

void Turn(RE::PlayerCharacter& player, double dt) {
    const double to = TC::Facing(found, facingChoice, player.data.angle.z);
    const double by = std::remainder(to - player.data.angle.z, 2.0 * std::numbers::pi);
    player.data.angle.z = static_cast<float>(player.data.angle.z + std::clamp(by, -12.0 * dt, 12.0 * dt));
}

bool Able(RE::PlayerCharacter& player) {
    auto* camera = RE::PlayerCamera::GetSingleton();
    const auto moving = player.DoGetCharacterState();
    return camera && camera->currentState && camera->currentState->id.get() == RE::CameraStates::k3rdPerson &&
        player.lifeState == 0 && player.knockState == 0 && !player.inSyncAnim &&
        player.interactingState == static_cast<RE::INTERACTING_STATE>(0) && !player.IsSwimming() &&
        !RE::PowerArmor::ActorInPowerArmor(player) && !RE::IsPlayerInDialogue() &&
        moving != RE::IMovementState::CHARACTER_STATE::kJumping &&
        moving != RE::IMovementState::CHARACTER_STATE::kInAir;
}

// Sees that the tag comes back: asks once more, then puts it on directly.
void CheckTag(RE::PlayerCharacter& player, double dt) {
    if (checkTag < 0) return;
    checkTag -= dt;
    if (checkTag > 0) return;
    checkTag = -1;
    if (!hadTag || steps.Now() != TC::State::Out) return;
    if (Tagged(player)) {
        spdlog::info("Take cover: own animation set is back");
        return;
    }
    auto* tag = Tag();
    auto* npc = Base();
    if (!tag || !npc) return;
    if (!calledBack && ChangeArchetype(player, tag)) {
        calledBack = true;
        checkTag = 1.0;
        spdlog::warn("Take cover: the tag is still off, asking again");
        return;
    }
    static_cast<RE::BGSKeywordForm*>(npc)->AddKeyword(tag);
    spdlog::warn("Take cover: put the tag back directly ({})", Tagged(player) ? "done" : "failed");
}

void Carry(RE::PlayerCharacter& player, TC::Do what) {
    switch (what) {
    case TC::Do::SwitchAway: {
        Note(player, "before the swap");
        // With some other mod's doing the tag may not be there at all, and then there is nothing to swap or put back.
        if (hadTag) ChangeArchetype(player, nullptr);
        break;
    }
    case TC::Do::Enter:
        if (steps.Tries() == 1) {
            Note(player, "after the swap");
            player.data.angle.z = static_cast<float>(TC::Facing(found, facingChoice, player.data.angle.z));
            Crouch(player, !found.tall);  // standing behind tall cover, crouched behind low
        }
        taken = Send(player, TC::EnterEvent(found.tall, side));
        break;
    case TC::Do::Exit:
        Send(player, "ExitCover");
        break;
    case TC::Do::SwitchBack:
        Crouch(player, false);  // standing again, as they were before they took cover
        if (hadTag) {
            ChangeArchetype(player, Tag());
            calledBack = false;
            checkTag = 1.0;
        }
        Note(player, "out of cover");
        break;
    case TC::Do::Nothing: break;
    }
}

bool Start(RE::PlayerCharacter& player) {
    const auto& at = player.data.location;
    const auto ray = [&player](double x, double y, double z, double dx, double dy, double reach) {
        const RE::NiPoint3 from{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)};
        const RE::NiPoint3 to{static_cast<float>(x + dx * reach), static_cast<float>(y + dy * reach), from.z};
        return SurfaceBeside(player, from, to);
    };
    const auto cover = TC::Find(at.x, at.y, at.z, player.data.angle.z, ray);
    if (!cover) {
        spdlog::info("Take cover: crouched with nothing close enough to take cover against");
        return false;
    }
    found = *cover;
    side = TC::Side(found, Looking().value_or(player.data.angle.z));
    entry = at;
    stickFree = taken = false;
    aimWas = fireWas = true;  // a button already down does not count
    spdlog::info("Take cover: {} cover {:.0f} away, wall out {:.2f} {:.2f}, ends right {:.0f} left {:.0f}, side {}",
        found.tall ? "tall" : "low", found.away, found.nx, found.ny, found.openRight, found.openLeft,
        side > 0 ? "right" : "left");
    return true;
}
}

void KeepScriptMachine(RE::BSScript::IVirtualMachine* vm) { machine = vm; }
RE::BSScript::IVirtualMachine* ScriptMachine() { return machine; }

void ConfigureTakeCover(bool enabled, int facing) {
    wanted = enabled;
    facingChoice = std::clamp(facing, 0, 2);
    spdlog::info("Take cover: {}, facing choice {}", wanted ? "on" : "off", facingChoice);
}

void TakeCoverDataReady() {
    hadTag = OnBase();
    spdlog::info("Take cover: the player's own animation tag is {}", hadTag ? "there" : "not there");
}

void TakeCoverLoaded() {
    calledBack = false;
    checkTag = 2.0;
}

void TakeCoverStep(RE::PlayerCharacter& player, float delta, bool menu) {
    const double dt = std::clamp<double>(delta, 0.0, 0.1);
    if (menu) return;  // cover holds through a pause
    CheckTag(player, dt);
    const bool sneaking = player.IsSneaking();
    quiet = std::max(0.0, quiet - dt);
    const bool changed = quiet <= 0 && sneaking != crouched;
    if (quiet <= 0) crouched = sneaking;

    const auto pad = Scintilla::Live::ReadPadAim();
    const bool aim = pad.aim || Down(VK_RBUTTON), fire = pad.attack || Down(VK_LBUTTON);
    const bool able = Able(player);

    TC::Seen seen;
    seen.drop = !able || !wanted;
    if (steps.Now() == TC::State::Out) {
        seen.start = wanted && able && changed && sneaking && !Anchored() && !aim && !fire && Start(player);
    } else {
        const double push = std::hypot(pad.lx, pad.ly);
        const bool keys = Down('W') || Down('A') || Down('S') || Down('D');
        if (push < 0.3 && !keys) stickFree = true;
        const bool moved = std::hypot(player.data.location.x - entry.x, player.data.location.y - entry.y) > 70.0;
        const char* why = changed ? "crouch pressed" : stickFree && (push > 0.6 || keys) ? "moved"
            : aim && !aimWas ? "aimed" : fire && !fireWas ? "fired" : Anchored() ? "lean held"
            : moved ? "carried away" : nullptr;
        seen.leave = why != nullptr;
        seen.taken = taken;
        seen.switched = !hadTag || !Tagged(player);
        if (why && steps.Now() != TC::State::Leaving) spdlog::info("Take cover: leaving, {}", why);
        if (steps.Now() == TC::State::Switching) Turn(player, dt);
    }
    aimWas = aim;
    fireWas = fire;

    const auto was = steps.Now();
    const auto what = steps.Step(dt, seen);
    Carry(player, what);
    if (was == TC::State::Entering && steps.Now() == TC::State::In) {
        Note(player, "in cover");
        NoteCoverPose();
    }
    if (steps.Now() == TC::State::Out) taken = false;
}

bool InCover() { return steps.Now() != TC::State::Out; }

void ResetTakeCover() {
    steps.Reset();
    taken = false;
    crouched = false;
    quiet = 1.0;
    checkTag = -1;
}
}
