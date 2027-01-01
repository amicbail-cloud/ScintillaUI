#include "PluginState.h"
#include "Movement.h"
#include "Cover.h"
#include "Grab.h"
#include "InspectCore.h"
#include "Pose.h"
#include "TakeCover.h"
#include "MoveCore.h"
#include "Live.h"

// How it works. With nothing in your hands the game already lets the camera orbit and runs the character towards where
// you push. With a weapon out it does not. So while the camera code runs, the weapon is reported as put away; the
// stick is handed to the game as "forward"; and the body is turned towards where you are pushing. The same approach as
// the open-source True Third Person (MIT); the turning follows True Directional Movement's behaviour.
namespace Scintilla::Plugin {
namespace {
using namespace Scintilla::Movement;

constexpr std::size_t kModifyMovementSlot = 0x125;  // Actor::ModifyMovementData
constexpr std::size_t kCombatStanceSlot = 0x03;     // IMovementPlayerControlsFilter::IsInCombatStance
constexpr std::size_t kControlsOutputSlot = 0x01;  // IMovementPlayerControls::GetControllerOutput
constexpr std::uint32_t kSprintingBit = 0x100;

bool wanted = true, followWanted = true;
Follow follow;
RE::NiPoint2 leftAt{};        // the orbit as it was left last frame, to see the player move it
double turnSpeed = 1.0;
bool installed = false, lateHooked = false;
Mode mode = Mode::Off;
AttackHold attack;
Bounce bounce;
Pace pace;
Feel chosenFeel;
Feel feel;                    // the chosen one as it is just now: weapon out or away, and what they carry
bool feelAway = true, easeTurns = true;
double weightStrength = 1.0;
double heft = 0, heftWait = 0;
bool walking = false;         // weapon away, third person: the game moves them, we only set the pace

// The orbit while it is ours: x is the camera's heading in the world, y its pitch relative to the character.
RE::NiPoint2 orbit{};
int reseed = 0;              // camera frames for which the orbit is pinned while the game settles
float anchorYaw = 0;
double cameraYaw = 0;        // the last heading seen, for handing the view back
float viewPitch = 0;
bool wasSheathed = true;

// Drawing or putting away a weapon, the game swings the camera round behind the character. For a moment the view is
// pinned where it was; should it still move after that, it is steered back.
constexpr double kPinned = 0.8, kSteered = 0.6;
struct { double heading = 0, pitch = 0, left = 0, best = 0; int stuck = 0; } keep;
double headingWas = 0, pitchWas = 0;
bool seen = false;           // whether there is an earlier view to hold on to

bool Pinned() { return keep.left > kSteered; }

Stick stick{};               // what the player is really pushing
RE::NiPoint2 given{}, taken{};
bool remapped = false, frozen = false;

RE::ThirdPersonState* ThirdPersonView() {
    auto* camera = RE::PlayerCamera::GetSingleton();
    if (!camera || !camera->currentState || camera->currentState->id.get() != RE::CameraStates::k3rdPerson) return nullptr;
    return static_cast<RE::ThirdPersonState*>(camera->currentState.get());
}

std::optional<double> CameraHeading() {
    const auto* view = RE::Main::WorldRootCamera();
    if (!view) return std::nullopt;
    const double x = view->worldToCam[0][0], y = view->worldToCam[0][1];  // the camera's right
    if (!std::isfinite(x) || !std::isfinite(y) || std::hypot(x, y) < 1e-5) return std::nullopt;
    return std::atan2(-y, x);
}

// Looking an item over, the view is ours whether or not the weapon is out. As it was, to go back to.
struct { bool on = false; RE::NiPoint2 saved{}, start{}; float pitch = 0; } around;  // the camera brought behind them

bool Orbiting(const RE::ThirdPersonState* state) {
    return (mode == Mode::Free || Pinned() || around.on) && state && state == ThirdPersonView() && !state->ironSights;
}

void HoldView(const RE::ThirdPersonState& state, bool drawn) {
    keep = {headingWas, pitchWas, kPinned + kSteered, 10.0, 0};
    spdlog::info("Movement: holding the view at {:.2f} as the weapon is {} (orbit {:.2f}, yaw {:.2f}, free look {}, "
        "shoulder {:.0f}/{:.0f}, zoom {:.2f})", keep.heading, drawn ? "drawn" : "put away", state.freeRotation.x,
        state.currentYaw, state.freeRotationEnabled, state.targetShoulderOffset.x, state.targetShoulderOffset.z,
        state.targetZoomOffset);
}

void Pin(RE::ThirdPersonState& state) {
    state.targetYaw = state.currentYaw = anchorYaw;
    state.freeRotation = orbit;
}

// One of the game's camera calls, with the weapon reported as put away so that it orbits.
template <class Native>
void WithOrbit(RE::ThirdPersonState* state, bool frame, Native&& native) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* camera = RE::PlayerCamera::GetSingleton();
    if (!player || !camera || !Orbiting(state)) { native(); return; }
    const bool pinned = Pinned();
    if (pinned) orbit = {static_cast<float>(keep.heading), static_cast<float>(keep.pitch)};
    if (reseed > 0) Pin(*state);
    else state->freeRotation = orbit;

    const bool enabled = state->freeRotationEnabled, ready = camera->freeRotationReady;
    state->freeRotationEnabled = true;
    camera->freeRotationReady = true;
    const auto weapon = player->weaponState;
    player->weaponState = RE::WEAPON_STATE::kSheathed;
    native();
    if (player->weaponState == RE::WEAPON_STATE::kSheathed) player->weaponState = weapon;
    // With the weapon away the game lets you look round your character. Left switched off here, it would swing the
    // camera behind them as soon as we let go.
    if (mode == Mode::Free || weapon != RE::WEAPON_STATE::kSheathed) {
        state->freeRotationEnabled = enabled;
        camera->freeRotationReady = ready;
    }

    if (reseed > 0) {
        Pin(*state);
        if (frame) --reseed;
    } else if (pinned)
        state->freeRotation = orbit;
    else
        orbit = state->freeRotation;
}

using UpdateFn = void (*)(RE::ThirdPersonState*, RE::BSTSmartPointer<RE::TESCameraState>&);
using DrawnFn = void (*)(RE::ThirdPersonState*, bool);
using FreeModeFn = void (*)(RE::ThirdPersonState*, bool, bool);
using RotationFn = void (*)(RE::ThirdPersonState*);
using LookFn = void (*)(RE::ThirdPersonState*, const RE::NiPoint2&);
using ModifyFn = void (*)(RE::Actor*, float, RE::NiPoint3&, RE::NiPoint3&);
using StanceFn = bool (*)(const RE::IMovementPlayerControlsFilter*);
using OutputFn = void (*)(RE::IMovementPlayerControls*, std::uint32_t, RE::PlayerControlsMovementData&);

REL::Relocation<UpdateFn> updateOriginal;
REL::Relocation<DrawnFn> drawnOriginal;
REL::Relocation<FreeModeFn> freeModeOriginal;
REL::Relocation<RotationFn> rotationOriginal;
REL::Relocation<LookFn> lookOriginal;
REL::Relocation<ModifyFn> modifyOriginal;
REL::Relocation<StanceFn> stanceOriginal;
REL::Relocation<OutputFn> outputOriginal;

// Stepping out to lean, the game turns their heading for a moment, and the view went with it. The heading they had is
// kept for as long as that lasts, unless it is their own stick or mouse that moves it.
constexpr double kLeanWatch = 1.5;  // seconds from the step out
struct {
    bool on = false, theirs = false;
    double yaw = 0, left = 0, told = 0;
    ULONGLONG looked = 0;
    int pushed = 0, notes = 0;
} lean;
void KeepLean(RE::PlayerCharacter& player, RE::ThirdPersonState* state) {
    if (!lean.on || lean.left <= 0 || !state || state != ThirdPersonView()) return;
    const double moved = WrapAngle(player.data.angle.z - lean.yaw);
    if (lean.theirs || GetTickCount64() - lean.looked < 100)
        lean.yaw = player.data.angle.z;
    else if (std::abs(moved) > 0.005) {
        if (lean.pushed < 40) {
            ++lean.pushed;
            spdlog::info("Lean view: heading turned by {:.2f} (orbit {:.2f}, yaw {:.2f}/{:.2f}), put back", moved,
                state->freeRotation.x, state->currentYaw, state->targetYaw);
        }
        player.data.angle.z = static_cast<float>(lean.yaw);
    }
    state->freeRotation.x = 0;
    state->targetYaw = state->currentYaw = player.data.angle.z;
}

void Update(RE::ThirdPersonState* state, RE::BSTSmartPointer<RE::TESCameraState>& next) {
    if (auto* player = RE::PlayerCharacter::GetSingleton()) KeepLean(*player, state);
    WithOrbit(state, true, [&] { updateOriginal(state, next); });
}
void Rotation(RE::ThirdPersonState* state) {
    WithOrbit(state, false, [&] { rotationOriginal(state); });
}
void Look(RE::ThirdPersonState* state, const RE::NiPoint2& input) {
    if (std::hypot(input.x, input.y) > 0.01F) {  // the player is looking about
        keep.left = 0;
        lean.looked = GetTickCount64();
    }
    WithOrbit(state, false, [&] { lookOriginal(state, input); });
}
void FreeMode(RE::ThirdPersonState* state, bool camera, bool modify) {
    if (mode != Mode::Free || !Orbiting(state)) freeModeOriginal(state, camera, modify);
}
// Drawing and holstering pick a new camera offset, and the game turns the view as it does so; the view is kept.
void Drawn(RE::ThirdPersonState* state, bool drawn) {
    const bool ours = installed && wanted && seen && mode != Mode::Strafe && state && state == ThirdPersonView() &&
        !state->ironSights && !Scintilla::Live::ReadPadAim().aim;
    if (!ours) { drawnOriginal(state, drawn); return; }
    HoldView(*state, drawn);
    const float target = state->targetYaw, current = state->currentYaw;
    drawnOriginal(state, drawn);
    state->freeRotation = {static_cast<float>(keep.heading), static_cast<float>(keep.pitch)};
    state->targetYaw = target;
    state->currentYaw = current;
}

bool Running(const RE::PlayerCharacter& player) {
    return mode == Mode::Free && player.weaponState == RE::WEAPON_STATE::kDrawn && !frozen;
}

bool InAir(const RE::PlayerCharacter& player) {
    const auto state = player.DoGetCharacterState();
    return state == RE::IMovementState::CHARACTER_STATE::kJumping || state == RE::IMovementState::CHARACTER_STATE::kInAir;
}

void Restore() {
    auto* controls = RE::PlayerControls::GetSingleton();
    if (remapped && controls && controls->data.moveInputVec.x == given.x && controls->data.moveInputVec.y == given.y)
        controls->data.moveInputVec = taken;
    remapped = false;
}

// With a weapon out the game is told "forward", as hard as the stick is pushed; where to is decided by turning the body.
// With it away only the strength of the push changes. Either way the pace is the chosen feel's.
void Remap(RE::PlayerCharacter& player, double dt) {
    Restore();
    auto* controls = RE::PlayerControls::GetSingleton();
    if (!controls || (mode != Mode::Free && !walking)) { pace.Reset(); return; }
    stick = bounce.Filter({controls->data.moveInputVec.x, controls->data.moveInputVec.y}, dt);
    const bool free = Running(player);
    if ((!free && !walking) || InCover()) return;
    const bool inAir = InAir(player);
    Stick paced = stick;
    if (inAir) pace.Reset();  // nothing to set off from or brake against
    else paced = pace.Step(stick, feel, dt);
    RE::NiPoint2 wantedInput{};
    if (free) {
        double drive = 0;
        if (Length(stick) > kDeadZone) {
            const double turn = WrapAngle(cameraYaw + std::atan2(stick.x, stick.y) - player.data.angle.z);
            drive = Drive(Length(paced), turn, inAir, easeTurns);
        } else if (pace.Braking())
            drive = Length(paced);  // straight on to a stop
        wantedInput = {0.0F, static_cast<float>(drive)};
    } else {
        if (!(feel.start > 0) || inAir || (Length(stick) <= kDeadZone && !pace.Braking())) return;
        wantedInput = {static_cast<float>(paced.x), static_cast<float>(paced.y)};
    }
    taken = controls->data.moveInputVec;
    given = wantedInput;
    controls->data.moveInputVec = given;
    remapped = true;
}

// The game works out its movement orders here. Standing still with a weapon out it would also turn the character to
// face the camera, which is taken out.
void ControlsOutput(RE::IMovementPlayerControls* self, std::uint32_t id, RE::PlayerControlsMovementData& output) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (player) Remap(*player, 0.0);
    outputOriginal(self, id, output);
    // In cover only the cover code turns them, unless they are out to look.
    if (player && InCover() && !CoverPeeking()) {
        output.rotationSpeed.z = 0.0F;
        output.targetAngle.z = player->data.angle.z;
        return;
    }
    if (!player || !Running(*player) || Length(stick) > kDeadZone) return;
    if (std::abs(output.movementSpeed) > 1.0F && !pace.Braking()) return;
    output.rotationSpeed.z = 0.0F;
    output.targetAngle.z = player->data.angle.z;
}

void Modify(RE::Actor* actor, float delta, RE::NiPoint3& move, RE::NiPoint3& angle) {
    modifyOriginal(actor, delta, move, angle);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (actor != player || !player) return;
    if (InCover() && !CoverPeeking()) { angle.z = 0; return; }
    const bool running = Running(*player);
    if (!running && !(walking && feel.turn < 0.999)) return;
    const auto camera = CameraHeading();
    if (!camera) return;
    if (!running) {  // weapon away: their turning is the game's, only held back to suit the weight and the feel
        if (Length(stick) <= kDeadZone) return;
        const double turn = WrapAngle(*camera + std::atan2(stick.x, stick.y) - player->data.angle.z);
        const Gait gait{(player->moveMode & kSprintingBit) != 0, InAir(*player)};
        angle.z = static_cast<float>(HeldTurn(angle.z, TurnStep(turn, delta, gait, turnSpeed * feel.turn)));
        return;
    }
    // Standing still, the character does not follow the camera round.
    if (Length(stick) <= kDeadZone) { angle.z = 0; return; }
    const double turn = WrapAngle(*camera + std::atan2(stick.x, stick.y) - player->data.angle.z);
    const Gait gait{(player->moveMode & kSprintingBit) != 0, InAir(*player)};
    angle.z = static_cast<float>(TurnStep(turn, delta, gait, turnSpeed * feel.turn));
}

// Out of the combat stance the game runs the way the body faces, rather than strafing.
bool Stance(const RE::IMovementPlayerControlsFilter* filter) {
    const bool native = stanceOriginal(filter);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || filter != static_cast<const RE::IMovementPlayerControlsFilter*>(player)) return native;
    return Running(*player) ? false : native;
}

// Scripted and forced animations, which must not be steered.
bool Forced(const RE::PlayerCharacter& player) {
    return player.inSyncAnim || player.knockState != 0 || player.staggered || player.aiControlledToPos ||
        player.aiControlledFromPos || player.aiControlledPackage;
}

bool Down(int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; }

// The character turns to where the camera looks, keeping the view where it was.
void FaceCamera(RE::PlayerCharacter& player) {
    player.data.angle.z = static_cast<float>(cameraYaw);
    player.data.angle.x = std::clamp(viewPitch, -1.5F, 1.5F);
    if (auto* camera = RE::PlayerCamera::GetSingleton())
        if (camera->currentState && camera->currentState->id.get() == RE::CameraStates::k3rdPerson) {
            auto* state = static_cast<RE::ThirdPersonState*>(camera->currentState.get());
            state->freeRotation = {};
            state->targetYaw = state->currentYaw = player.data.angle.z;
        }
    player.Update3DPosition(false);
}

// These two sit on parts of objects that only exist once a game is running.
void HookRunning(RE::PlayerCharacter& player, RE::PlayerControls& controls) {
    if (lateHooked) return;
    lateHooked = true;
    auto* filter = static_cast<RE::IMovementPlayerControlsFilter*>(&player);
    REL::Relocation<std::uintptr_t> stance{ *reinterpret_cast<std::uintptr_t*>(filter) };
    stanceOriginal = stance.write_vfunc(kCombatStanceSlot, Stance);
    auto* source = static_cast<RE::IMovementPlayerControls*>(&controls);
    REL::Relocation<std::uintptr_t> output{ *reinterpret_cast<std::uintptr_t*>(source) };
    outputOriginal = output.write_vfunc(kControlsOutputSlot, ControlsOutput);
}

}

// Only the heading: the camera stays exactly where it is, pitch and all.
void FaceView(RE::PlayerCharacter& player) {
    const auto heading = CameraHeading();
    if (!heading) return;
    player.data.angle.z = static_cast<float>(*heading);
    if (auto* state = ThirdPersonView(); state && !Orbiting(state)) {
        state->freeRotation.x = 0;
        state->targetYaw = state->currentYaw = player.data.angle.z;
    }
    player.Update3DPosition(false);
}

void KeepView(RE::PlayerCharacter& player, RE::ThirdPersonState* state, const Scintilla::Live::PadAim& pad, double dt) {
    if (keep.left <= 0) return;
    keep.left -= dt;
    const auto heading = CameraHeading();
    if (!state || !heading || std::hypot(pad.x, pad.y) > 0.15) { keep.left = 0; return; }  // the stick is in charge
    const double error = WrapAngle(keep.heading - *heading);
    static int told = 0;
    if (told < 60 && std::abs(error) > 0.03) {
        ++told;
        spdlog::info("Movement: view off by {:.2f} while held (body {:.2f}, orbit {:.2f}, yaw {:.2f}/{:.2f})", error,
            player.data.angle.z, state->freeRotation.x, state->currentYaw, state->targetYaw);
    }
    if (Pinned() || std::abs(error) < 0.01) return;
    if (std::abs(error) < std::abs(keep.best) - 0.005) {
        keep.best = error;
        keep.stuck = 0;
    } else if (++keep.stuck > 12) {  // steering is doing nothing, or harm
        spdlog::info("Movement: could not steer the view back");
        keep.left = 0;
        return;
    }
    state->freeRotation.x += static_cast<float>(error * 0.4);
}

void ConfigureMovement(const MovementOptions& chosen) {
    wanted = chosen.enabled;
    followWanted = chosen.cameraFollows;
    turnSpeed = std::clamp(chosen.turnSpeed, 25, 300) / 100.0;
    chosenFeel = feel = FeelFor(chosen.feel);
    feelAway = chosen.feelAway;
    easeTurns = chosen.easeTurns;
    weightStrength = std::clamp(chosen.carryWeight, 0, 150) / 100.0;
    heftWait = 0;
    spdlog::info("Movement: {} (turn speed {}%, feel {}{}, carried weight {}%, ease into turns {})",
        wanted ? "on" : "off", chosen.turnSpeed, chosen.feel, feelAway ? ", weapon away too" : "", chosen.carryWeight,
        easeTurns);
}

double MovementLean() { return feel.lean; }

void InstallMovement() {
    if (installed) return;
    // Both would steer the camera and the character at once.
    if (GetModuleHandleW(L"TrueThirdPerson.dll")) {
        spdlog::warn("Movement: True Third Person is installed, leaving movement to it");
        return;
    }
    installed = true;
    REL::Relocation<std::uintptr_t> camera{ RE::VTABLE::ThirdPersonState[0] };
    updateOriginal = camera.write_vfunc(0xB, Update);
    drawnOriginal = camera.write_vfunc(0x11, Drawn);
    freeModeOriginal = camera.write_vfunc(0x13, FreeMode);
    rotationOriginal = camera.write_vfunc(0x14, Rotation);
    lookOriginal = camera.write_vfunc(0x15, Look);
    REL::Relocation<std::uintptr_t> actor{ RE::VTABLE::PlayerCharacter[0] };
    modifyOriginal = actor.write_vfunc(kModifyMovementSlot, Modify);
    spdlog::info("Movement: ready");
}

// Looking an item over, the view comes round behind them and down to a set angle, going over as the camera does and
// coming back with it. Only the heading of the free view is used; up and down is their aim's own pitch, as it is for
// the lock-on. An offset left on top of it was fed back by the game with a weapon out, and ran away to the sky.
void InspectLook(RE::PlayerCharacter& player, RE::ThirdPersonState* state) {
    const auto look = InspectCamera();
    const bool on = state && look && look->blend > 0;
    if (on && !around.on) {
        const auto heading = CameraHeading();
        if (!heading) return;
        around = {true, mode == Mode::Free ? orbit : state->freeRotation, {}, player.data.angle.x};
        around.start = {static_cast<float>(*heading), player.data.angle.x + around.saved.y};
        anchorYaw = player.data.angle.z;
        reseed = 2;
    }
    if (on) {
        const double there = std::clamp(look->blend, 0.0, 1.0);
        orbit = {static_cast<float>(around.start.x + WrapAngle(player.data.angle.z - around.start.x) * there), 0.0F};
        player.data.angle.x = static_cast<float>(around.start.y + (look->tilt - around.start.y) * there);
        keep.left = 0;
        if (reseed == 0) state->freeRotation = orbit;
    } else if (around.on) {
        around.on = false;
        orbit = around.saved;
        player.data.angle.x = around.pitch;
        if (!state) return;
        if (mode == Mode::Free || player.weaponState == RE::WEAPON_STATE::kSheathed) {
            state->freeRotation = orbit;
        } else {
            state->freeRotation = {};
            state->targetYaw = state->currentYaw = player.data.angle.z;
        }
        anchorYaw = player.data.angle.z;
        if (mode == Mode::Free) reseed = 2;
    }
}

void MovementBefore(RE::PlayerCharacter& player, float delta, bool locked, bool menu) {
    Restore();
    if (menu) { walking = false; pace.Reset(); }
    if (!installed || menu) return;  // a menu leaves everything as it was
    const double dt = std::clamp<double>(delta, 0.0, 0.1);
    auto* controls = RE::PlayerControls::GetSingleton();
    if (controls) HookRunning(player, *controls);
    auto* state = ThirdPersonView();
    const auto pad = Scintilla::Live::ReadPadAim();
    const auto gun = static_cast<RE::GUN_STATE>(player.gunState);

    Situation s;
    s.enabled = wanted && controls;
    s.thirdPerson = state != nullptr;
    s.weaponOut = player.weaponState != RE::WEAPON_STATE::kSheathed;
    s.holstering = player.weaponState == RE::WEAPON_STATE::kWantToSheathe || player.weaponState == RE::WEAPON_STATE::kSheathing;
    s.able = player.lifeState == 0 && player.interactingState == static_cast<RE::INTERACTING_STATE>(0) &&
        !player.IsSwimming() && !RE::PowerArmor::ActorInPowerArmor(player);
    s.aiming = pad.aim || Anchored() || Down(VK_RBUTTON) || gun == RE::GUN_STATE::kSighted || gun == RE::GUN_STATE::kFireSighted;
    s.locked = locked;
    s.attacking = attack.Step(pad.attack || Down(VK_LBUTTON) || gun == RE::GUN_STATE::kFire || player.meleeAttackState != 0, dt);
    // In cover the camera stays free and nothing turns them to face it.
    if (InCover() && !CoverPeeking()) s.aiming = s.locked = s.attacking = false;

    // The view of a moment ago is the one to keep: this frame's may already have swung.
    if (!s.thirdPerson || !s.enabled) keep.left = 0;
    else if (seen && s.weaponOut == wasSheathed && !s.aiming && !s.locked) HoldView(*state, s.weaponOut);
    if (s.aiming || s.locked || s.attacking) keep.left = 0;
    KeepView(player, state, pad, dt);
    seen = false;
    if (state)
        if (const auto heading = CameraHeading()) {
            seen = true;
            if (keep.left <= 0) {
                headingWas = *heading;
                pitchWas = mode == Mode::Free ? orbit.y : state->freeRotation.y;
            }
        }

    const Mode next = Decide(s, mode);
    if (next != mode) {
        if (next == Mode::Free) {
            if (const auto heading = CameraHeading()) {
                anchorYaw = player.data.angle.z;
                const bool held = keep.left > 0;
                orbit = {static_cast<float>(held ? keep.heading : *heading),
                    held ? static_cast<float>(keep.pitch) : wasSheathed && state ? state->freeRotation.y : 0.0F};
                reseed = 2;
                bounce.Reset();
                mode = next;
            }
        } else {
            // Drawn straight into an aim or a swing: the character turns to where the camera already looks.
            const bool drawnToAct = mode == Mode::Off && next == Mode::Strafe && wasSheathed && seen;
            if (drawnToAct) {
                cameraYaw = headingWas;
                viewPitch = static_cast<float>(player.data.angle.x + pitchWas);
            }
            // Holstering keeps the free camera, as the game does; anything else turns the character to the view.
            if ((mode == Mode::Free || drawnToAct) && player.lifeState == 0 && (next == Mode::Strafe || s.weaponOut)) {
                auto* camera = RE::PlayerCamera::GetSingleton();
                const bool firstPerson = camera && camera->currentState &&
                    camera->currentState->id.get() == RE::CameraStates::kFirstPerson;
                if (state || firstPerson) FaceCamera(player);
            }
            mode = next;
        }
        spdlog::info("Movement: {}", mode == Mode::Free ? "free" : mode == Mode::Strafe ? "facing the camera" : "off");
    }
    wasSheathed = !s.weaponOut;

    // Out of cover to lean or aim: watch the heading they stepped out with.
    const bool peeking = InCover() && CoverPeeking() && mode == Mode::Strafe && !s.locked;
    if (peeking && !lean.on) {
        lean.yaw = player.data.angle.z;
        lean.left = kLeanWatch;
        lean.told = 0;
    }
    lean.on = peeking;
    lean.theirs = std::abs(pad.x) > 0.15;
    if (peeking && lean.left > 0) {
        lean.left -= dt;
        if ((lean.told -= dt) <= 0 && lean.notes < 40) {
            ++lean.notes;
            lean.told = 0.25;
            const auto view = CameraHeading();
            spdlog::info("Lean view: {:.2f} to go, body {:.2f}, picture {:.2f}", lean.left, player.data.angle.z,
                view.value_or(0));
        }
        KeepLean(player, state);
    }
    frozen = Forced(player);
    walking = controls && s.thirdPerson && s.able && !s.weaponOut && !frozen;
    // What they carry, looked at now and then: it does not change from one frame to the next.
    if ((heftWait -= dt) <= 0) {
        heftWait = 0.5;
        const double was = heft;
        auto* values = RE::ActorValue::GetSingleton();
        heft = weightStrength > 0 && values && values->carryWeight
            ? Heft(player.GetWeightInContainer(), player.GetActorValue(*values->carryWeight))
            : 0.0;
        if (std::abs(heft - was) > 0.2) spdlog::info("Movement: load now {:.0f}%", heft * 100);
    }
    feel = Loaded(s.weaponOut || feelAway ? chosenFeel : Feel{}, heft * weightStrength);
    InspectLook(player, state);
    if (mode != Mode::Free) {
        follow.quiet = 0;
        leftAt = orbit;
        Remap(player, dt);
        return;
    }

    if (const auto heading = CameraHeading()) {
        cameraYaw = *heading;
        // The stick, the mouse or anything else having turned the view counts as the player looking about.
        const bool looking = std::hypot(pad.x, pad.y) > 0.15 || reseed > 0 ||
            std::abs(WrapAngle(orbit.x - leftAt.x)) > 0.004 || std::abs(orbit.y - leftAt.y) > 0.004;
        const bool running = std::hypot(pad.lx, pad.ly) > 0.5 || Down('W') || Down('A') || Down('D');
        const double turn = follow.Step(player.data.angle.z - *heading, followWanted && running && !s.attacking, looking, dt);
        orbit.x += static_cast<float>(turn);
    }
    leftAt = orbit;
    viewPitch = player.data.angle.x + orbit.y;
    Remap(player, dt);
}

void MovementAfter() { Restore(); }
bool MovingFreely() { return installed && mode == Mode::Free; }
bool FeelOnFoot() { return installed && walking && feelAway && chosenFeel.start > 0; }
bool FacingForAction() { return mode == Mode::Strafe; }

void ResetMovement() {
    Restore();
    around = {};
    mode = Mode::Off;
    reseed = 0;
    keep.left = 0;
    lean.on = false;
    seen = false;
    follow.quiet = 0;
    wasSheathed = true;
    attack.Reset();
    bounce.Reset();
    pace.Reset();
    walking = false;
}
}
