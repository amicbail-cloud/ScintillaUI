#include "PluginState.h"
#include "TakeCover.h"
#include "TakeCoverCore.h"
#include "Cover.h"
#include "Grab.h"
#include "Live.h"
#include "LockOn.h"
#include "Pose.h"
#include "Select.h"
#include "SpotCore.h"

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

constexpr unsigned kActionButton = 0x1000;  // A
constexpr unsigned kCrouchButton = 0x0080;  // the right stick pressed in, as the game has crouch
constexpr double kRestance = 0.5;           // after cover, how long their stance is asked for again
constexpr double kWalkIn = 140.0;           // units a second they are brought to the wall at
constexpr double kWalkFor = 1.4;            // and for how long at most: the wall may stop them short of the mark
constexpr double kDrawFor = 2.5;            // how long a gun is waited for
constexpr double kRiseAfter = 0.3;          // into looking over something low

TC::Machine steps;
TC::Found found;
TC::Wall wall;
TC::Spot target;
TC::Held button{TC::kHoldButton}, pull{TC::kHoldAway}, over{TC::kHoldAcross};
int side = 1;
bool stoodCrouched = false, stickFree = false, fireWas = false, swapWas = false, taken = false;
bool walkingIn = false;
bool low = false;  // the crouched animations: behind something low, or crouched when they took cover
bool blind = false, crouchWas = false;
bool lowSide = false;  // behind something low: out the side rather than over the top
double restance = 0;  // out of cover: how long left to see they are standing or crouched as chosen
double walked = 0;             // how long they have been brought towards the wall
double drawing = 0;            // how long left to wait for the gun; above 0, cover follows when it is out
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

bool ByCorner() {
    return steps.Now() != TC::State::Out && TC::ByCorner(wall, side, wall.Along(target.x, target.y));
}

// Which way the figure's chest has come round to, against the way they are turned: positive for their right.
bool ComeRound() {
    const auto chest = CoverChest();
    return !chest || *chest * side > 0.3;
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

void TurnTo(RE::PlayerCharacter& player, double to, double dt) {
    const double by = std::remainder(to - player.data.angle.z, 2.0 * std::numbers::pi);
    player.data.angle.z = static_cast<float>(player.data.angle.z + std::clamp(by, -12.0 * dt, 12.0 * dt));
}
void Turn(RE::PlayerCharacter& player, double dt) {
    TurnTo(player, TC::Facing(found, facingChoice, player.data.angle.z), dt);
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

// In low cover the signal that starts a shot is swapped for the one that goes the way the stick says.
std::atomic<int> shotWay{0};  // 0 left alone, 1 over the top, 2 out the side
using NotifyFn = bool (*)(RE::IAnimationGraphManagerHolder*, const RE::BSFixedString&);
REL::Relocation<NotifyFn> notifyOriginal;
bool Notify(RE::IAnimationGraphManagerHolder* holder, const RE::BSFixedString& event) {
    const int way = shotWay.load();
    const char* name = way ? event.c_str() : nullptr;
    if (!name || !TC::Same(std::string_view{name}.substr(0, 6), "attack")) return notifyOriginal(holder, event);
    const auto other = TC::OtherShot(name, way == 1);
    const bool swapped = other && notifyOriginal(holder, RE::BSFixedString{other->data()});
    const bool taken = swapped || notifyOriginal(holder, event);
    static std::atomic<int> said{0};
    if (said.fetch_add(1) < 40)
        spdlog::info("Take cover: shot signal {} in low cover, wanted {}: {}", name, way == 1 ? "over" : "the side",
            swapped ? other->data() : taken ? "left as it was" : "refused");
    return taken;
}
void HookShots(RE::PlayerCharacter& player) {
    static bool done = false;
    if (done) return;
    done = true;
    auto* holder = static_cast<RE::IAnimationGraphManagerHolder*>(&player);
    REL::Relocation<std::uintptr_t> table{ *reinterpret_cast<std::uintptr_t*>(holder) };
    notifyOriginal = table.write_vfunc(0x1, Notify);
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
            Crouch(player, low);  // crouched behind low cover, or if they came in crouched
        }
        taken = Send(player, TC::EnterEvent(!low, side));
        break;
    case TC::Do::Cross:
        taken = Send(player, TC::EnterEvent(!low, side));  // straight across, without coming out
        break;
    case TC::Do::Shift:
        Crouch(player, low);
        taken = Send(player, TC::EnterEvent(!low, side));  // down or up where they are
        break;
    case TC::Do::Exit:
        Send(player, "ExitCover");
        taken = false;
        break;
    case TC::Do::SwitchBack:
        // As they were before they took cover, or as last chosen in it. Crouch is still held off for a moment.
        Crouch(player, stoodCrouched);
        restance = kRestance;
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

// How far along the wall it ends each way, as the green boxes find it: closer than the first look, and further.
void FindCorners(RE::PlayerCharacter& player, double floor) {
    const auto point = [](Spot::Vec v) {
        return RE::NiPoint3{static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
    };
    const Spot::Cast cast = [&](Spot::Vec from, Spot::Vec to) {
        return SurfaceBeside(player, point(from), point(to));
    };
    for (const int way : {1, -1}) {
        const Spot::Face face{{wall.x, wall.y, floor + Spot::kChest}, {-wall.ny * way, wall.nx * way, 0},
            {wall.nx, wall.ny, 0}};
        if (const auto edge = Spot::EdgeOf(cast, face, floor))
            (way > 0 ? wall.right : wall.left) = std::max(0.0, wall.Along(edge->foot.x, edge->foot.y) * way);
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
        spdlog::info("Take cover: nothing close enough to take cover against");
        return false;
    }
    found = *cover;
    wall = TC::WallOf(found, at.x, at.y);
    const double look = Looking().value_or(player.data.angle.z);
    stoodCrouched = player.IsSneaking();
    low = !found.tall || stoodCrouched;
    if (found.tall) FindCorners(player, at.z);
    const auto corner = TC::CornerSide(wall, 0, look, TC::kCornerWalk);
    side = corner ? *corner : TC::Side(found, look);
    // By a corner of something tall they go to it; otherwise straight in to the wall.
    target = corner && found.tall ? TC::AtCorner(wall, *corner) : TC::Stand(wall, at.x, at.y);
    entry = at;
    stickFree = taken = blind = lowSide = false;
    walkingIn = true;
    walked = 0;
    fireWas = true;  // a trigger already down does not count
    pull.Reset();
    over.Reset();
    spdlog::info("Take cover: {} cover {:.0f} away, wall out {:.2f} {:.2f}, ends right {:.0f} left {:.0f}, side {}{}{}",
        found.tall ? "tall" : "low", found.away, found.nx, found.ny, wall.right, wall.left,
        side > 0 ? "right" : "left", corner ? ", by the corner" : "", stoodCrouched ? ", crouched" : "");
    return true;
}

bool PutAway(const RE::PlayerCharacter& player) {
    return player.weaponState == RE::WEAPON_STATE::kSheathed ||
        player.weaponState == RE::WEAPON_STATE::kWantToSheathe ||
        player.weaponState == RE::WEAPON_STATE::kSheathing;
}

// The gun first: with it away the game takes no notice of being told to take cover. True once cover can begin.
bool Begin(RE::PlayerCharacter& player, double dt, bool asked, bool able) {
    if (drawing <= 0) {
        if (!asked || !able || !Start(player)) return false;
        if (player.weaponState == RE::WEAPON_STATE::kDrawn) return true;
        spdlog::info("Take cover: drawing their weapon first (state {})", static_cast<int>(player.weaponState));
        player.DrawWeaponMagicHands(true);
        drawing = kDrawFor;
        return false;
    }
    const double before = drawing;
    drawing -= dt;
    if (!able) {
        drawing = 0;
        return false;
    }
    if (player.weaponState == RE::WEAPON_STATE::kDrawn) {
        drawing = 0;
        return Start(player);  // looked for again, as they may have moved
    }
    if (before > kDrawFor - 0.6 && drawing <= kDrawFor - 0.6 && PutAway(player)) player.DrawWeaponMagicHands(true);
    if (drawing <= 0) spdlog::warn("Take cover: the weapon did not come out");
    return false;
}

void Place(RE::PlayerCharacter& player, double x, double y) {
    const RE::NiPoint3 to{static_cast<float>(x), static_cast<float>(y), player.data.location.z};
    player.SetPosition(to, true);
}

// Brought up to the wall on the way in, and from then on only kept from drifting along it, off a corner. Once there,
// the game is not argued with about how near the wall they can stand: the body is drawn the rest of the way (Pose.cpp).
void Hold(RE::PlayerCharacter& player, double dt) {
    const auto state = steps.Now();
    const auto& at = player.data.location;
    if (state == TC::State::Out || state == TC::State::Leaving) return;
    if (walkingIn) {
        const double dx = target.x - at.x, dy = target.y - at.y, off = std::hypot(dx, dy);
        walked += dt;
        if (off >= 1.0 && walked < kWalkFor) {
            if (walked <= dt) spdlog::info("Take cover: moving them to the wall, {:.0f} to go", off);
            const double step = std::min(1.0, kWalkIn * dt / off);
            Place(player, at.x + dx * step, at.y + dy * step);
            return;
        }
        // Where they ended up is where they are held, whether or not that is all the way.
        spdlog::info("Take cover: against the wall, {:.0f} from it (asked {:.0f})", wall.Out(at.x, at.y),
            wall.Out(target.x, target.y));
        target = {at.x, at.y};
        entry = at;
        walkingIn = false;
        return;
    }
    const double drift = wall.Along(at.x, at.y) - wall.Along(target.x, target.y);
    if (std::abs(drift) > 6.0) Place(player, at.x + wall.ny * drift, at.y - wall.nx * drift);
}
}

void KeepScriptMachine(RE::BSScript::IVirtualMachine* vm) { machine = vm; }
RE::BSScript::IVirtualMachine* ScriptMachine() { return machine; }

std::optional<TC::Wall> CoverWall() {
    const auto state = steps.Now();
    if (state != TC::State::Entering && state != TC::State::In && state != TC::State::Crossing &&
        state != TC::State::Turning && state != TC::State::Shifting)
        return std::nullopt;
    return wall;
}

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

void TakeCoverStep(RE::PlayerCharacter& player, float delta, bool menu, unsigned swapButton) {
    const double dt = std::clamp<double>(delta, 0.0, 0.1);
    if (menu) {
        button.Spend();  // a button used in a menu is not for here
        PulseFire(false);
        return;          // cover holds through a pause
    }
    CheckTag(player, dt);
    HookShots(player);

    const auto pad = Scintilla::Live::ReadPadAim();
    const bool aim = pad.aim || Down(VK_RBUTTON), fire = pad.attack || Down(VK_LBUTTON);
    const bool action = (pad.buttons & kActionButton) != 0 || Down('E');
    const bool swap = (pad.buttons & swapButton) != 0;
    const bool crouch = (pad.buttons & kCrouchButton & ~swapButton) != 0 || Down(VK_LCONTROL);
    const bool out = steps.Now() == TC::State::Out;
    const bool able = Able(player);
    if (restance > 0) {
        restance -= dt;
        if (out && able) Crouch(player, stoodCrouched);
    }

    // Out of cover, the button belongs to whatever the game's prompt names, and to an item that can be inspected.
    const bool held = button.Step(dt, action, !out || !(PromptInReach(player) || ItemOnOffer()));

    TC::Seen seen;
    seen.drop = !able || !wanted;
    if (out) {
        const bool asked = held && wanted && !Anchored() && !aim && !fire;
        seen.start = Begin(player, dt, asked, able && wanted);
    } else {
        // Leaning or aiming brings them out to look; by a corner, the trigger alone fires round it.
        seen.peek = Anchored() || aim;
        // By a corner, or behind something low, the trigger alone fires round or over it without leaving.
        const bool fires = (ByCorner() || !found.tall) && HoldingGun(player);
        // The stick and the keys as the screen shows them.
        double x = pad.lx, y = pad.ly;
        if (Down('A')) x -= 1;
        if (Down('D')) x += 1;
        if (Down('W')) y += 1;
        if (Down('S')) y -= 1;
        // The stick has to be let go after anything else it did before it can take them out or turn them.
        if (seen.peek) stickFree = false;
        else if (std::hypot(x, y) < 0.3) stickFree = true;
        const auto push = TC::Stick(found, Looking().value_or(player.data.angle.z), x, y);
        const bool away = pull.Step(dt, stickFree && push.away > 0.6 && push.away >= std::abs(push.right));
        const bool moved = std::hypot(player.data.location.x - entry.x, player.data.location.y - entry.y) > 100.0;
        const char* why = held ? "action button held" : away ? "stick pulled away"
            : fire && !fireWas && !seen.peek && !fires ? "fired" : PutAway(player) ? "weapon put away"
            : moved && !walkingIn ? "carried away" : nullptr;
        seen.leave = why != nullptr;
        seen.taken = taken;
        seen.crossed = ComeRound();
        seen.switched = (!hadTag || !Tagged(player)) && !walkingIn;  // and they are where they are going
        if (why && steps.Now() != TC::State::Leaving) spdlog::info("Take cover: leaving, {}", why);
        if (steps.Now() == TC::State::Switching) Turn(player, dt);
        // Where they have to come out to turn, they turn along the wall, not to look at it.
        if (steps.Now() == TC::State::Turning)
            TurnTo(player, std::atan2(side * found.RightX(), side * found.RightY()), dt);

        // The stick to either side faces them that way; the swap button faces them the other.
        // Which way out of low cover is settled before they lean, and kept while they do.
        if (stickFree) lowSide = TC::OutTheSide(lowSide, push.right, push.away, side);
        if (found.tall || !ByCorner()) lowSide = false;
        const int way = push.right > 0 ? 1 : -1;
        const bool flick = over.Step(dt, stickFree && std::abs(push.right) > 0.6 &&
            std::abs(push.right) > std::abs(push.away) && way != side);
        if (steps.Now() == TC::State::In && !seen.leave && !seen.peek && (flick || (swap && !swapWas))) {
            side = -side;
            if (flick) lowSide = !found.tall && ByCorner();  // turned by the stick to a corner, that side is chosen
            seen.turn = true;
            stickFree = false;
            pull.Reset();
            spdlog::info("Take cover: turning to the {}", side > 0 ? "right" : "left");
        } else if (steps.Now() == TC::State::In && !seen.leave && !seen.peek && crouch && !crouchWas) {
            low = !low;
            stoodCrouched = low;  // and that is how they come out
            seen.stance = true;
            spdlog::info("Take cover: {}", low ? "getting down" : "standing up");
        }
    }
    fireWas = fire;
    swapWas = swap;
    crouchWas = crouch;

    const auto was = steps.Now();
    const auto what = steps.Step(dt, seen);
    Carry(player, what);
    Hold(player, dt);
    const auto now = steps.Now();
    // Behind something low, looking out is looking over it: up, once the cover animation has begun to let go.
    if (now == TC::State::Peeking && !found.tall && !lowSide && steps.Time() > kRiseAfter) Crouch(player, false);
    if (was == TC::State::Entering && now == TC::State::In) {
        Note(player, "in cover");
        NoteCoverPose();
    }
    if (was != now) {
        if (was == TC::State::Crossing && now == TC::State::In) spdlog::info("Take cover: came straight round");
        if (was == TC::State::Shifting && now == TC::State::In) {
            Note(player, "changed height");
            NoteCoverPose();
        }
        if (was == TC::State::Shifting && now == TC::State::Turning)
            spdlog::info("Take cover: would not change height in place, out and in again");
        if (was == TC::State::Crossing && now == TC::State::Turning)
            spdlog::info("Take cover: would not come straight round (chest {:.2f}), out and in again",
                CoverChest().value_or(0));
        if (now == TC::State::Peeking)
            spdlog::info("Take cover: out to look{}", ByCorner() ? " round the corner" : low ? " over" : "");
        if (was == TC::State::Peeking && now == TC::State::Entering) spdlog::info("Take cover: back into cover");
    }
    if (now == TC::State::Out) taken = false;
    blind = now == TC::State::In && !seen.peek && (ByCorner() || !found.tall) && HoldingGun(player);
    shotWay = now == TC::State::In && !found.tall ? (lowSide ? 2 : 1) : 0;
    const auto gun = static_cast<RE::GUN_STATE>(player.gunState);
    PulseFire(blind && !AutomaticGun(player), gun == RE::GUN_STATE::kFire || gun == RE::GUN_STATE::kFireSighted);
}

bool InCover() { return steps.Now() != TC::State::Out; }
bool CoverPeeking() { return steps.Now() == TC::State::Peeking; }
bool CoverBlindFire() { return blind; }

std::optional<CoverPeek> PeekLean() {
    if (!InCover()) return std::nullopt;
    const double toWall = std::atan2(-found.nx, -found.ny);
    // Behind something low they look over it, stood up for that in the step, or out the side the stick is held.
    if (!found.tall) return CoverPeek{lowSide ? static_cast<double>(side) : 0.0, toWall};
    if (ByCorner()) return CoverPeek{static_cast<double>(side), toWall};
    return std::nullopt;
}

std::optional<CoverArrow> ArrowShown(const RE::PlayerCharacter& player) {
    if (steps.Now() != TC::State::In) return std::nullopt;
    const bool round = found.tall ? ByCorner() : lowSide;
    if (!round && found.tall) return std::nullopt;
    const auto& at = player.data.location;
    // Round the side: out past their shoulder that way. Over: above them, towards what hides them.
    if (round) {
        const double x = side * found.RightX(), y = side * found.RightY();
        return CoverArrow{at.x + x * 45.0, at.y + y * 45.0, at.z + (low ? 62.0 : 95.0), x, y, false};
    }
    return CoverArrow{at.x - found.nx * 15.0, at.y - found.ny * 15.0, at.z + 108.0, 0, 0, true};
}

std::optional<std::pair<double, double>> CoverCorner() {
    const auto state = steps.Now();
    if (state == TC::State::Switching || state == TC::State::Leaving || !ByCorner()) return std::nullopt;
    return std::pair{side * found.RightX(), side * found.RightY()};
}

void ResetTakeCover() {
    steps.Reset();
    button.Reset();
    taken = walkingIn = blind = crouchWas = false;
    drawing = restance = 0;
    PulseFire(false);
    shotWay = 0;
    lowSide = false;
    checkTag = -1;
}
}
