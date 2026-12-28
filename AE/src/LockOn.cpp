#include "PluginState.h"
#include "LockOn.h"
#include "LockOnCore.h"

// Third-person target lock, held on the normal aim button. A hook on the player's per-frame update turns the character until the
// camera faces the target; because the error is measured from the camera, the shoulder offset is covered.
namespace Scintilla::Plugin {
namespace {
using namespace Scintilla::LockOn;

constexpr double kUnitsPerMeter = 70.0;
constexpr double kCone = 0.45;             // radians either side of the middle of the screen
constexpr double kLostSightSeconds = 1.5;
constexpr std::size_t kUpdateSlot = 0xCF;  // Actor::Update

struct Held {
    std::uint32_t id = 0;
    double yaw = 0, pitch = 0;             // what we left the player at last frame
    double unseen = 0;
    bool first = true;
    Flick flick;
    StickFlick stick;
} held;

int hidden = 0;
bool markerShown = false, wasAiming = false, settingsRead = false;
bool enabled = true, noAutoAim = true, lineOfSight = true;
double range = 50.0 * kUnitsPerMeter;
double turnSpeed = 9.0;

void ReadSettings() {
    if (settingsRead) return;
    settingsRead = true;
    const auto ini = ReadIni("Data/F4SE/Plugins/ScintillaUI.ini");
    if (const auto it = ini.find("bLockOn"); it != ini.end()) enabled = it->second != 0;
    if (const auto it = ini.find("bLockOnLineOfSight"); it != ini.end()) lineOfSight = it->second != 0;
    if (const auto it = ini.find("bNoAutoAim"); it != ini.end()) noAutoAim = it->second != 0;
    if (const auto it = ini.find("iLockOnRangeMeters"); it != ini.end()) range = std::clamp(it->second, 5, 200) * kUnitsPerMeter;
    if (const auto it = ini.find("iLockOnTurnSpeed"); it != ini.end()) turnSpeed = std::clamp(it->second, 3, 30);
    spdlog::info("Lock-on: {} (range {:.0f} m)", enabled ? "on" : "off", range / kUnitsPerMeter);
}

void Marker(const std::string& text) {
    if (!domReady || !ViewValid()) return;
    api->InteropCall(g_view, "hudLock", text.c_str());
}

void Release(const char* why) {
    if (held.id) spdlog::info("Lock-on: released ({})", why);
    held = Held{};
    if (markerShown) Marker("null");
    markerShown = false;
}

// The game's own auto-aim bends shots towards enemies, which would fight the lock and its accuracy.
void DisableAutoAim() {
    auto* settings = RE::GameSettingCollection::GetSingleton();
    if (!settings) return;
    constexpr std::pair<const char*, float> values[] = {
        {"fAutoAimScreenPercentage", -1.0F},
        {"fAutoAimMaxDegrees", 0.0F},
        {"fAutoAimMaxDegrees3rdPerson", 0.0F},
    };
    for (const auto& [name, value] : values) {
        if (auto* setting = settings->GetSetting(name)) setting->SetFloat(value);
        else spdlog::warn("Lock-on: game setting {} not found", name);
    }
}

// True while the aim button has the gun up, whatever it is bound to on mouse or controller.
// Reloading with the button held must not drop the lock.
bool Aiming(RE::PlayerCharacter& player) {
    const auto gun = static_cast<RE::GUN_STATE>(player.gunState);
    return gun == RE::GUN_STATE::kSighted || gun == RE::GUN_STATE::kFireSighted
        || (wasAiming && gun == RE::GUN_STATE::kReloading);
}

RE::ThirdPersonState* ThirdPerson() {
    auto* camera = RE::PlayerCamera::GetSingleton();
    if (!camera || !camera->currentState || camera->currentState->id.get() != RE::CameraStates::k3rdPerson) return nullptr;
    return static_cast<RE::ThirdPersonState*>(camera->currentState.get());
}

// The torso bone named in the creature's body part data, so the point follows the animation (a hovering bloatfly
// included). The middle of the model is the fallback.
std::optional<Point> AimPoint(RE::Actor& actor, const char** used = nullptr) {
    auto* model = actor.Get3D();
    if (!model) return std::nullopt;
    if (auto* race = actor.race; race && race->bodyPartData) {
        using Part = RE::BGSBodyPartData::PartType;
        for (const auto type : {Part::Torso, Part::COM}) {
            const auto* part = race->bodyPartData->partArray[type];
            if (!part || part->nodeName.empty()) continue;
            if (const auto* node = model->GetObjectByName(part->nodeName)) {
                if (used) *used = part->nodeName.c_str();
                const auto& at = node->world.translate;
                return Point{at.x, at.y, at.z};
            }
        }
    }
    if (used) *used = "model centre";
    const auto& centre = model->worldBound.center;
    return Point{centre.x, centre.y, centre.z};
}

// One ray from the camera on the line-of-sight layer. bLockOnLineOfSight=0 turns it off if it ever misjudges.
bool Visible(RE::PlayerCharacter& player, RE::Actor& target, const Point& from, const Point& to) {
    if (!lineOfSight) return true;
    auto* cell = player.GetParentCell();
    if (!cell) return true;
    const auto vec = [](const Point& p) {
        return RE::NiPoint3{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)};
    };
    RE::bhkPickData pick;
    pick.SetStartEnd(vec(from), vec(to));
    pick.castQuery.m_filterData.m_collisionFilterInfo = static_cast<std::uint32_t>(RE::COL_LAYER::kLOS);
    auto* hit = cell->Pick(pick);
    if (!pick.HasHit()) return true;
    auto* ref = hit ? RE::TESObjectREFR::FindReferenceFor3D(hit) : nullptr;
    return ref == &target || ref == &player || pick.GetHitFraction() > 0.95F;
}

bool Valid(RE::PlayerCharacter& player, RE::Actor& actor) {
    return &actor != &player && !actor.IsDisabled() && !actor.IsDead(false) && actor.GetHostileToActor(&player);
}

std::vector<Candidate> Candidates(RE::PlayerCharacter& player, const Point& eye) {
    std::vector<Candidate> out;
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists) return out;
    hidden = 0;
    for (const auto& handle : lists->highActorHandles) {
        const auto actor = handle.get();
        if (!actor || !Valid(player, *actor)) continue;
        const auto point = AimPoint(*actor);
        if (!point) continue;
        const double distance = std::hypot(point->x - eye.x, point->y - eye.y, point->z - eye.z);
        if (distance > range) continue;
        if (!Visible(player, *actor, eye, *point)) { ++hidden; continue; }
        out.push_back({actor->GetFormID(), AnglesTo(eye, *point), distance});
    }
    return out;
}

void Take(RE::PlayerCharacter& player, std::uint32_t id) {
    held.id = id;
    held.unseen = 0;
    held.yaw = player.data.angle.z;
    held.pitch = player.data.angle.x;
    held.first = true;
    const char* used = "no model";
    if (auto* actor = RE::TESForm::GetFormByID<RE::Actor>(id)) AimPoint(*actor, &used);
    spdlog::info("Lock-on: target {:08X} (aim point {})", id, used);
}

void ShowMarker(const RE::NiCamera& camera, const Point& p) {
    const auto& m = camera.worldToCam;
    const auto row = [&](int i) { return m[i][0] * p.x + m[i][1] * p.y + m[i][2] * p.z + m[i][3]; };
    const double depth = row(3);
    const bool hidden = depth <= 1e-4 || Scintilla::Live::LatestNativeHud().hidden;
    if (hidden) {
        if (markerShown) Marker("null");
        markerShown = false;
        return;
    }
    const double x = (row(0) / depth + 1.0) / 2.0, y = (1.0 - row(1) / depth) / 2.0;
    Marker(std::format("{{\"x\":{:.4f},\"y\":{:.4f}}}", x, y));
    markerShown = true;
}

void Frame(RE::PlayerCharacter& player, double dt) {
    ReadSettings();
    if (!enabled || !session || !options.live) { Release("off"); return; }

    const bool aiming = Aiming(player);
    const bool pressed = aiming && !wasAiming;
    wasAiming = aiming;
    if (!aiming) { Release("aim released"); return; }
    if (!pressed && !held.id) return;

    auto* state = ThirdPerson();
    auto* camera = RE::Main::WorldRootCamera();
    if (!state || !camera) { Release("not in third person"); return; }
    if (!player.GetWeaponMagicDrawn()) { Release("weapon holstered"); return; }
    if (BlockingMenu()) return;

    const auto& at = camera->world.translate;
    const Point eye{at.x, at.y, at.z};
    const auto& m = camera->worldToCam;
    const Angles view = AnglesTo({}, {m[3][0], m[3][1], m[3][2]});

    if (pressed) {
        const auto picked = PickInitial(Candidates(player, eye), view, kCone, range);
        if (!picked) { spdlog::info("Lock-on: nothing to lock ({} hostiles out of sight)", hidden); return; }
        Take(player, *picked);
    }

    auto* target = RE::TESForm::GetFormByID<RE::Actor>(held.id);
    if (!target || !Valid(player, *target) || !AimPoint(*target)) {
        // Killed or gone: move to whoever is now nearest the middle of the screen.
        const auto next = PickInitial(Candidates(player, eye), view, kCone, range);
        if (!next) { Release("target gone"); return; }
        Take(player, *next);
        target = RE::TESForm::GetFormByID<RE::Actor>(held.id);
        if (!target) { Release("target gone"); return; }
    }
    auto point = AimPoint(*target);
    if (!point) { Release("no model"); return; }

    held.unseen = Visible(player, *target, eye, *point) ? 0.0 : held.unseen + dt;
    if (held.unseen > kLostSightSeconds) { Release("out of sight"); return; }
    if (std::hypot(point->x - eye.x, point->y - eye.y, point->z - eye.z) > range * 1.2) { Release("out of range"); return; }

    // Anything that moved the view since last frame was the player pushing the mouse or stick.
    const double pushed = held.first ? 0.0 : Wrap(player.data.angle.z - held.yaw) + state->freeRotation.x;
    held.first = false;
    state->freeRotation.x = 0;
    state->freeRotation.y = 0;
    // A controller is read from the stick itself: the game slows look input while aiming, too much to tell a flick from it.
    const double stickX = Scintilla::Live::RightStickX();
    int direction = held.stick.Feed(stickX, dt);
    if (std::abs(stickX) >= StickFlick::kRelease) held.flick.Reset();
    else if (const int mouse = held.flick.Feed(pushed, dt)) direction = mouse;
    if (direction) {
        const auto candidates = Candidates(player, eye);
        if (const auto next = PickSwitch(candidates, held.id, direction)) {
            const Flick flick = held.flick;  // keep the cooldowns across the switch
            const StickFlick stick = held.stick;
            Take(player, *next);
            held.flick = flick;
            held.stick = stick;
            held.first = false;
            if (auto* other = RE::TESForm::GetFormByID<RE::Actor>(held.id))
                if (const auto p = AimPoint(*other)) point = p;
        }
    }

    // Undo the push, then close part of the gap between where the camera looks and the target.
    const double share = Ease(turnSpeed, dt);
    const Angles want = AnglesTo(eye, *point);
    const double baseYaw = pushed == 0.0 ? player.data.angle.z : held.yaw;
    const double basePitch = pushed == 0.0 ? player.data.angle.x : held.pitch;
    held.yaw = baseYaw + Wrap(want.yaw - view.yaw) * share;
    held.pitch = std::clamp(basePitch + (want.pitch - view.pitch) * share, -1.5, 1.5);
    player.data.angle.z = static_cast<float>(held.yaw);
    player.data.angle.x = static_cast<float>(held.pitch);
    ShowMarker(*camera, *point);
}

using UpdateFn = void (*)(RE::PlayerCharacter*, float);
REL::Relocation<UpdateFn> original;

void PlayerUpdate(RE::PlayerCharacter* player, float delta) {
    original(player, delta);
    if (player) Guard([&] { Frame(*player, std::clamp<double>(delta, 0.0, 0.1)); });
}
}

void InstallLockOn() {
    static bool installed = false;
    if (installed) return;
    installed = true;
    REL::Relocation<std::uintptr_t> vtable{ RE::VTABLE::PlayerCharacter[0] };
    original = vtable.write_vfunc(kUpdateSlot, PlayerUpdate);
    ReadSettings();
    if (enabled && noAutoAim) DisableAutoAim();
    spdlog::info("Lock-on: ready");
}

void ResetLockOn() {
    Release("load");
    wasAiming = false;
    settingsRead = false;
}
}
