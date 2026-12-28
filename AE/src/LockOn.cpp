#include "PluginState.h"
#include "LockOn.h"
#include "LockOnCore.h"
#include "AccuracyCore.h"
#include "Live.h"

// Third-person target lock, held on the normal aim button. A hook on the player's per-frame update turns the character until the
// camera faces the target; because the error is measured from the camera, the shoulder offset is covered.
namespace Scintilla::Plugin {
namespace {
using namespace Scintilla::LockOn;

constexpr double kUnitsPerMeter = 70.0;
constexpr double kCone = 0.45;             // radians either side of the middle of the screen
constexpr double kCombatCone = 0.9;        // wider in a fight, when nothing is near the middle
constexpr double kLostSightSeconds = 0.5;
constexpr double kSearchSeconds = 0.1;     // how often to look again while aiming at nothing
constexpr double kNearTarget = 35.0;       // a hit this close to the aim point counts as the target
constexpr double kStepPast = 50.0;         // how far to move on after passing through a body
constexpr double kStepVolume = 5.0;        // and after an invisible volume, kept short so a wall on its edge still counts
constexpr int kMaxSteps = 12;
constexpr std::size_t kUpdateSlot = 0xCF;  // Actor::Update

struct Held {
    std::uint32_t id = 0;
    double yaw = 0, pitch = 0;             // what we left the player at last frame
    double unseen = 0;
    bool first = true;
    Flick flick;
    StickFlick stick;
    std::uint32_t timed = 0;               // the target that aimed and targetSpeed belong to
    double aimed = 0, targetSpeed = 0;
    Point targetWas;
} held;

// The player's own spread is kept while it is overridden, and put back when the lock lets go.
struct {
    RE::AimModel* model = nullptr;
    RE::BGSAimModel::Data data;
} saved;
Point playerWas;
Notice notice;
double playerSpeed = 0;
bool spread = true, showOdds = true, badModelLogged = false;
double spreadScale = 1.0;

int hidden = 0;
std::string blocker;                       // what hides the hidden hostile nearest the middle of the screen, for the log
double searchWait = 0, sinceLook = 0;
double circleOpacity = 0.7;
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
    if (const auto it = ini.find("bLockOnSpread"); it != ini.end()) spread = it->second != 0;
    if (const auto it = ini.find("bLockOnShowOdds"); it != ini.end()) showOdds = it->second != 0;
    if (const auto it = ini.find("iLockOnSpreadPercent"); it != ini.end()) spreadScale = std::clamp(it->second, 10, 500) / 100.0;
    spdlog::info("Lock-on: {} (range {:.0f} m)", enabled ? "on" : "off", range / kUnitsPerMeter);
}

// Scoped weapons lock on twice as far (100 m unless changed in the ini).
double Reach() { return std::string_view(Scintilla::Live::WeaponType()) == "marksman" ? range * 2.0 : range; }

void Marker(const std::string& text) {
    if (!domReady || !ViewValid()) return;
    api->InteropCall(g_view, "hudLock", text.c_str());
}

// The equipped gun and the game's live copy of its aim model. The model names its owner, which proves the read is sound.
struct Gun {
    RE::TESObjectWEAP* weapon = nullptr;
    RE::TESObjectWEAP::InstanceData* instance = nullptr;
    RE::AimModel* aim = nullptr;
};

Gun ReadGun(RE::PlayerCharacter& player) {
    Gun out;
    auto* process = player.currentProcess;
    auto* middleHigh = process ? process->middleHigh : nullptr;
    if (!middleHigh) return out;
    RE::BSAutoLock lock{middleHigh->equippedItemsLock};
    for (auto& equipped : middleHigh->equippedItems) {
        auto* weapon = equipped.item.object ? equipped.item.object->As<RE::TESObjectWEAP>() : nullptr;
        if (!weapon || equipped.equipIndex.index != 0 || weapon->weaponData.type.get() != RE::WEAPON_TYPE::kGun) continue;
        out.weapon = weapon;
        out.instance = static_cast<RE::TESObjectWEAP::InstanceData*>(equipped.item.instanceData.get());
        auto* state = equipped.data ? RE::fallout_cast<RE::EquippedWeaponData*>(equipped.data.get()) : nullptr;
        out.aim = state ? state->aimModel : nullptr;
        if (out.aim && out.aim->actor != &player) {
            if (!badModelLogged) spdlog::warn("Lock-on: the aim model did not check out, spread left alone");
            badModelLogged = true;
            out.aim = nullptr;
        }
        break;
    }
    return out;
}

void RestoreSpread() {
    if (!saved.model) return;
    if (auto* player = RE::PlayerCharacter::GetSingleton(); player && ReadGun(*player).aim == saved.model)
        saved.model->aimModelData = saved.data;
    saved.model = nullptr;
}

// Writes the cone the game will scatter shots in. Its own crouch, sights and sustained-fire changes are flattened,
// so the number shown is the whole story.
void SetSpread(RE::AimModel& aim, double degrees) {
    const auto cone = static_cast<float>(degrees);
    auto& data = aim.aimModelData;
    data.aimModelMinConeDegrees = cone;
    data.aimModelMaxConeDegrees = cone;
    data.aimModelConeIncreasePerShot = 0.0F;
    data.aimModelConeSneakMultiplier = 1.0F;
    data.aimModelConeIronSightsMultiplier = 1.0F;
    aim.fireConeSize = cone;
}

// Highest rank held of the base-game perk that covers this kind of gun.
int PerkRank(RE::PlayerCharacter& player, std::string_view type) {
    using Ranks = std::array<std::uint32_t, 5>;
    constexpr Ranks gunslinger{0x4A09F, 0x4A0A9, 0x4A0AA, 0x6FA1E, 0x65E24};
    constexpr Ranks rifleman{0x4A0B6, 0x4A0B7, 0x4A0B8, 0x6FA20, 0x65E52};
    constexpr Ranks commando{0x4A0C5, 0x4A0C6, 0x4A0C7, 0x6FA24, 0x65E0D};
    constexpr Ranks heavy{0x4A0D6, 0x4A0D7, 0x4A0D8, 0x65E2A, 0x65E2B};
    const Ranks* ranks = type == "pistol" ? &gunslinger : type == "automatic" ? &commando : type == "heavy" ? &heavy
        : type == "launcher" ? nullptr : &rifleman;
    if (!ranks) return 0;
    for (int i = 4; i >= 0; --i)
        if (auto* perk = RE::TESForm::GetFormByID<RE::BGSPerk>((*ranks)[i]); perk && player.GetPerkRank(perk) > 0) return i + 1;
    return 0;
}

double Speed(double smoothed, const RE::NiPoint3& now, Point& was, double dt) {
    const double moved = std::hypot(now.x - was.x, now.y - was.y) / kUnitsPerMeter;
    was = {now.x, now.y, now.z};
    if (dt <= 0 || moved > 3.0) return smoothed;  // a teleport or a load, not a step
    return smoothed + (moved / dt - smoothed) * Ease(6.0, dt);
}

double Perception(RE::PlayerCharacter& player) {
    auto* values = RE::ActorValue::GetSingleton();
    return values && values->perception ? player.GetActorValue(*values->perception) : 5.0;
}

struct Odds { double chance = 0, radius = 0; const char* band = ""; };

std::optional<Odds> Judge(RE::PlayerCharacter& player, RE::Actor& target, const Point& point, double dt) {
    const Gun gun = ReadGun(player);
    if (saved.model && saved.model != gun.aim) saved.model = nullptr;  // that gun is gone, its copy with it
    if (!gun.weapon) return std::nullopt;

    if (held.timed != held.id) {
        held.timed = held.id;
        held.aimed = held.targetSpeed = 0;
        held.targetWas = {target.data.location.x, target.data.location.y, target.data.location.z};
    }
    if (held.unseen == 0) held.aimed += dt;
    held.targetSpeed = Speed(held.targetSpeed, target.data.location, held.targetWas, dt);

    Scintilla::Accuracy::Conditions c;
    c.type = Scintilla::Live::WeaponType();
    const auto& at = player.data.location;
    const double distance = std::hypot(point.x - at.x, point.y - at.y, point.z - (at.z + 100.0));
    c.meters = distance / kUnitsPerMeter;
    c.targetSpeed = held.targetSpeed;
    c.playerSpeed = playerSpeed;
    c.aimSeconds = held.aimed;
    c.crouched = player.IsSneaking();
    c.perkRank = PerkRank(player, c.type);
    c.level = player.GetLevel();
    c.perception = Perception(player);
    if (gun.aim) {
        const auto& own = saved.model == gun.aim ? saved.data : gun.aim->aimModelData;
        c.sightedCone = own.aimModelMinConeDegrees * own.aimModelConeIronSightsMultiplier;
    }

    auto* model = target.Get3D();
    const double size = model ? std::clamp(model->worldBound.fRadius * 0.35, 10.0, 60.0) : 28.0;
    Odds odds;
    const double degrees = Scintilla::Accuracy::ConeDegrees(c) * spreadScale;
    const RE::TESObjectWEAP::InstanceData& data = gun.instance ? *gun.instance : gun.weapon->weaponData;
    const int pellets = data.rangedData ? std::clamp<int>(data.rangedData->numProjectiles, 1, 30) : 1;
    odds.radius = Scintilla::Accuracy::SpreadRadius(degrees, distance);
    odds.chance = Scintilla::Accuracy::HitChance(odds.radius, size, pellets);
    odds.band = Scintilla::Accuracy::RangeName(c.meters);

    if (spread && gun.aim) {
        if (!saved.model) {
            saved.model = gun.aim;
            saved.data = gun.aim->aimModelData;
            spdlog::info("Lock-on: gun spread {:.2f} to {:.2f} degrees, sights x{:.2f}, type {}, perk rank {}",
                saved.data.aimModelMinConeDegrees, saved.data.aimModelMaxConeDegrees,
                saved.data.aimModelConeIronSightsMultiplier, c.type, c.perkRank);
        }
        SetSpread(*gun.aim, degrees);
    }
    return odds;
}

void Release(const char* why) {
    RestoreSpread();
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

// Trigger boxes and acoustic spaces are invisible, but the ray hits them, and they fill doorways and windows.
bool Invisible(const RE::TESObjectREFR& ref) {
    if (ref.extraList && ref.extraList->HasType(RE::EXTRA_DATA_TYPE::kPrimitive)) return true;
    const auto* base = ref.GetObjectReference();
    return base && base->GetFormType() == RE::ENUM_FORM_ID::kASPC;
}

// One ray on the line-of-sight layer. Only scenery blocks it: the player's own body, other actors and invisible volumes
// are stepped past, never taken as proof of a clear view.
bool Clear(RE::PlayerCharacter& player, RE::Actor& target, const Point& from, const Point& to, std::string* why) {
    auto* cell = player.GetParentCell();
    if (!cell) return true;
    const double dx = to.x - from.x, dy = to.y - from.y, dz = to.z - from.z;
    const double length = std::hypot(dx, dy, dz);
    if (length <= kNearTarget) return true;
    const auto along = [&](double t) {
        return RE::NiPoint3{static_cast<float>(from.x + dx * t), static_cast<float>(from.y + dy * t),
                            static_cast<float>(from.z + dz * t)};
    };
    double start = 0.0;  // share of the way already known to be clear
    for (int step = 0; step < kMaxSteps; ++step) {
        RE::bhkPickData pick;
        pick.SetStartEnd(along(start), along(1.0));
        pick.castQuery.m_filterData.m_collisionFilterInfo = static_cast<std::uint32_t>(RE::COL_LAYER::kLOS);
        auto* hit = cell->Pick(pick);
        if (!pick.HasHit()) return true;
        const double at = start + (1.0 - start) * pick.GetHitFraction();
        auto* ref = hit ? RE::TESObjectREFR::FindReferenceFor3D(hit) : nullptr;
        if (ref == &target || (1.0 - at) * length <= kNearTarget) return true;
        const bool body = ref && (ref == &player || ref->As<RE::Actor>());
        if (!body && !(ref && Invisible(*ref))) {
            if (why) {
                const auto* base = ref ? ref->GetObjectReference() : nullptr;
                *why = std::format("'{}' ref {:08X} {} at {:.1f} of {:.1f} m", hit ? hit->name.c_str() : "",
                    ref ? ref->GetFormID() : 0, base ? base->GetFormTypeString() : "none",
                    at * length / kUnitsPerMeter, length / kUnitsPerMeter);
            }
            return false;
        }
        start = at + (body ? kStepPast : kStepVolume) / length;
        if (start >= 1.0) return true;
    }
    return false;
}

// A door frame can cover one line and not another, so a target counts as seen if either the camera or the character's
// head has a clear line to the aim point or the upper body. bLockOnLineOfSight=0 turns the check off.
bool Visible(RE::PlayerCharacter& player, RE::Actor& target, const Point& eye, const Point& point, std::string* why = nullptr) {
    if (!lineOfSight) return true;
    Point upper = point;
    if (auto* model = target.Get3D()) {
        const auto& bound = model->worldBound;
        upper = {bound.center.x, bound.center.y, bound.center.z + bound.fRadius * 0.5};
    }
    if (Clear(player, target, eye, point, why) || Clear(player, target, eye, upper, nullptr)) return true;
    auto* model = player.Get3D();
    const auto* node = model ? model->GetObjectByName("HEAD") : nullptr;
    if (!node) return false;
    const auto& at = node->world.translate;
    const Point head{at.x, at.y, at.z};
    return Clear(player, target, head, point, nullptr) || Clear(player, target, head, upper, nullptr);
}

bool Valid(RE::PlayerCharacter& player, RE::Actor& actor) {
    return &actor != &player && !actor.IsDisabled() && !actor.IsDead(false) && actor.GetHostileToActor(&player);
}

std::vector<Candidate> Candidates(RE::PlayerCharacter& player, const Point& eye, const Angles& view) {
    std::vector<Candidate> out;
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists) return out;
    hidden = 0;
    blocker.clear();
    double nearestHidden = 10.0;
    for (const auto& handle : lists->highActorHandles) {
        const auto actor = handle.get();
        if (!actor || !Valid(player, *actor)) continue;
        const auto point = AimPoint(*actor);
        const auto& stand = player.data.location;
        if (!point || !InFront({stand.x, stand.y, stand.z}, *point, view.yaw)) continue;
        const double distance = std::hypot(point->x - eye.x, point->y - eye.y, point->z - eye.z);
        if (distance > Reach()) continue;
        std::string why;
        if (!Visible(player, *actor, eye, *point, &why)) {
            ++hidden;
            if (const double off = AngleBetween(AnglesTo(eye, *point), view); off < nearestHidden) {
                nearestHidden = off;
                blocker = std::format("{:08X}, {:.0f} degrees off centre, behind {}", actor->GetFormID(), off * 57.3, why);
            }
            continue;
        }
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

void ShowMarker(const RE::NiCamera& camera, const Point& p, const std::optional<Odds>& odds) {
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
    std::string extra;
    if (odds) {
        extra += std::format(",\"a\":{:.2f}", circleOpacity);
        // How wide the spread circle looks: a point one radius to the camera's right, projected the same way.
        const double length = std::hypot(m[0][0], m[0][1], m[0][2]);
        if (length > 0) {
            const Point side{p.x + m[0][0] / length * odds->radius, p.y + m[0][1] / length * odds->radius,
                             p.z + m[0][2] / length * odds->radius};
            const auto at = [&](int i) { return m[i][0] * side.x + m[i][1] * side.y + m[i][2] * side.z + m[i][3]; };
            if (at(3) > 1e-4) extra = std::format(",\"r\":{:.4f}", std::abs((at(0) / at(3) + 1.0) / 2.0 - x));
        }
        if (showOdds)
            extra += std::format(",\"hit\":{},\"band\":\"{}\"", static_cast<int>(std::lround(odds->chance * 100)), odds->band);
    }
    Marker(std::format("{{\"x\":{:.4f},\"y\":{:.4f}{}}}", x, y, extra));
    markerShown = true;
}

void Frame(RE::PlayerCharacter& player, double dt) {
    ReadSettings();
    if (!enabled || !session || !options.live) { Release("off"); return; }

    playerSpeed = Speed(playerSpeed, player.data.location, playerWas, dt);
    const bool aiming = Aiming(player);
    const bool pressed = aiming && !wasAiming;
    wasAiming = aiming;
    if (!aiming) Release("aim released");

    auto* state = ThirdPerson();
    auto* camera = RE::Main::WorldRootCamera();
    if (!state || !camera) { Release("not in third person"); return; }
    if (BlockingMenu()) return;

    const auto& at = camera->world.translate;
    const Point eye{at.x, at.y, at.z};
    const auto& m = camera->worldToCam;
    const Angles view = AnglesTo({}, {m[3][0], m[3][1], m[3][2]});

    // Look around a few times a second, aiming or not: the time to notice something starts when it comes into view.
    sinceLook += dt;
    searchWait -= dt;
    const bool looking = searchWait <= 0 || pressed;
    std::vector<Candidate> inView;
    if (looking) {
        inView = Candidates(player, eye, view);
        std::vector<std::uint32_t> ids;
        for (const auto& c : inView) ids.push_back(c.id);
        if (held.id) ids.push_back(held.id);
        notice.Look(ids, sinceLook);
        sinceLook = 0;
        searchWait = kSearchSeconds;
    }

    if (!aiming) return;
    if (!player.GetWeaponMagicDrawn()) { Release("weapon holstered"); return; }

    // With nothing locked, keep looking while the aim is held, so something that comes into view is picked up.
    if (!held.id) {
        if (!looking) return;
        const double needed = SnapSeconds(Perception(player), PerkRank(player, Scintilla::Live::WeaponType()));
        std::vector<Candidate> noticed;
        for (const auto& c : inView)
            if (notice.Ready(c.id, needed)) noticed.push_back(c);
        auto picked = PickInitial(noticed, view, kCone, Reach());
        if (!picked && player.IsInCombat()) picked = PickInitial(noticed, view, kCombatCone, Reach());
        if (!picked) {
            if (pressed) spdlog::info("Lock-on: nothing to lock ({} in view, {} noticed, {} out of sight{}{})", inView.size(),
                noticed.size(), hidden, blocker.empty() ? "" : "; nearest ", blocker);
            return;
        }
        Take(player, *picked);
    }

    auto* target = RE::TESForm::GetFormByID<RE::Actor>(held.id);
    // Killed or gone: let go, and the next one has to be noticed like any other.
    if (!target || !Valid(player, *target) || !AimPoint(*target)) { Release("target gone"); return; }
    auto point = AimPoint(*target);
    if (!point) { Release("no model"); return; }

    held.unseen = Visible(player, *target, eye, *point) ? 0.0 : held.unseen + dt;
    if (held.unseen > kLostSightSeconds) { Release("out of sight"); return; }
    if (std::hypot(point->x - eye.x, point->y - eye.y, point->z - eye.z) > Reach() * 1.2) { Release("out of range"); return; }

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
        const auto candidates = Candidates(player, eye, view);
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
    ShowMarker(*camera, *point, Judge(player, *target, *point, dt));
}

using UpdateFn = void (*)(RE::PlayerCharacter*, float);
REL::Relocation<UpdateFn> original;

void PlayerUpdate(RE::PlayerCharacter* player, float delta) {
    original(player, delta);
    if (player) Guard([&] { Frame(*player, std::clamp<double>(delta, 0.0, 0.1)); });
}
}

void ConfigureLockOn(const Scintilla::Ini& defaults, const Scintilla::Ini& changes) {
    int seeThrough = 30;
    for (const auto* ini : {&defaults, &changes})
        if (const auto it = ini->find("iLockOnCircleSeeThrough"); it != ini->end()) seeThrough = it->second;
    circleOpacity = 1.0 - std::clamp(seeThrough, 0, 100) / 100.0;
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
    notice.Clear();
    settingsRead = false;
}
}
