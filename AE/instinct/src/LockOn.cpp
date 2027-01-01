#include "PluginState.h"
#include "CameraCore.h"
#include "InspectCore.h"
#include "LockOn.h"
#include "Damage.h"
#include "Spot.h"
#include "EnemyCard.h"
#include "Movement.h"
#include "Pose.h"
#include "Select.h"
#include "Grab.h"
#include "GrabCore.h"
#include "Cover.h"
#include "TakeCover.h"
#include "Menu.h"
#include "Scope.h"
#include "LockOnCore.h"
#include "TallyCore.h"
#include "AccuracyCore.h"
#include "Effects.h"
#include "Situation.h"
#include "Live.h"

// Third-person target lock, held on the normal aim button. A hook on the player's per-frame update turns the character until the
// camera faces the target; because the error is measured from the camera, the shoulder offset is covered.
namespace Scintilla::Plugin {
namespace {
using namespace Scintilla::LockOn;
namespace Cam = Scintilla::Camera;

constexpr double kUnitsPerMeter = 70.0;
constexpr double kLostSightSeconds = 0.5;
constexpr double kSearchSeconds = 0.1;     // how often to look again while aiming at nothing
constexpr double kNearTarget = 35.0;       // a hit this close to the aim point counts as the target
constexpr double kStepPast = 50.0;         // how far to move on after passing through a body
constexpr double kStepVolume = 5.0;        // and after an invisible volume, kept short so a wall on its edge still counts
constexpr int kMaxSteps = 12;
constexpr std::size_t kUpdateSlot = 0xCF;  // Actor::Update
constexpr double kPartGlide = 12.0;        // how quickly the aim flows from one body part to another

struct Held {
    std::uint32_t id = 0;
    double yaw = 0, pitch = 0;             // what we left the player at last frame
    double unseen = 0;
    bool first = true;
    Flick flick;
    StickFlick stick;
    std::uint32_t timed = 0;               // the target that the settling and its movement belong to
    double unsettled = 1, targetSpeed = 0;
    double targetX = 0, targetY = 0;       // its movement, metres a second
    Point targetWas;
    KeepUp follow;                         // keeping up with it
    double offCentre = 0;                  // how far the crosshair is from the part aimed at, in game units
    const RE::TESObjectWEAP* gun = nullptr;  // the gun whose rounds are being counted
    std::uint32_t rounds = 0;
    bool committed = false;                // the bumper is holding this target, and the stick picks its parts
    Zone zone = Zone::Torso;
    int part = -1;                         // the body part type aimed at; -1 is the torso
    Point offset;                          // from the torso to where the aim is, gliding
    PartFlick parts;
    Flick pitchFlick;
    Scintilla::Perks::Focus focus;         // how long the aim has stayed on one part
    Wander wander;                         // the player's own aiming while locked
} held;

// The target area: how big (1 is out to the corners) and how solid it is drawn. After the player has aimed away from a
// target, nothing is taken until the stick is let go, and that target not until it has left the area.
double areaSize = 0.5, areaOpacity = 0.3;
double areaDrawn = 0;  // the radius wanted on screen this frame, as a share of its width; 0 for none
std::uint32_t aimedAway = 0;
bool waitForStick = false;
bool modifier = false;                     // the bumper, or the VATS key on a keyboard
bool holdWasDown = false;
Binds binds;
unsigned blocked = 0;                      // XInput bits of the buttons whose own game action is switched off
bool heldStill = false;  // walking is off while leaning
bool leadShots = true;
int relaxedPull = 40;      // game units the camera sits further back while nothing is being aimed at
unsigned padButtons = 0;
bool swapButton = false;                   // the swap shoulder button is down
bool swapWas = false, lockingThirdPerson = false, wasLocking = false;
Shoulder shoulder;
double shoulderReport = 0;  // seconds until the log says where a swapped camera ended up

// A held body part, kept for a moment after the target goes out of sight (a stagger or a duck behind cover).
struct { std::uint32_t id = 0; Zone zone = Zone::Torso; int part = -1; double left = 0; } remembered;
constexpr double kRememberPartSeconds = 4.0;

// Rounds fired at a locked target and whether they landed, so the shown chance can be checked against the game.
Scintilla::Tally::Hits tally;
unsigned tallyLines = 0;

// The player's own spread is kept while it is overridden, and put back when the lock lets go.
struct {
    RE::AimModel* model = nullptr;
    RE::BGSAimModel::Data data;
} saved;
Point playerWas;
Notice notice;
double playerSpeed = 0;
bool breathing = false;                     // holding breath through a scope
double tapFor = 0;                          // how long the hold button has been down with a scoped gun
bool spread = true, showOdds = true, badModelLogged = false;
bool showOrb = true, showRing = true, aimPercent = true;   // the three things at the target
int percentPlace = 1;                                      // where on the ring the % sits, clockwise from the top
int panelView = 2, panelZone = 2;                          // off, bar, icons or expanded; one of eight screen spots
double spreadScale = 1.0;

int hidden = 0;
std::string blocker;                       // what hides the hidden hostile nearest the middle of the screen, for the log
double searchWait = 0, sinceLook = 0;
double coneOpacity = 0.2, orbOpacity = 1.0, ringOpacity = 0.7, textOpacity = 1.0;
bool markerShown = false, wasAiming = false, settingsRead = false;
bool enabled = true, noAutoAim = true, lineOfSight = true;
double range = 50.0 * kUnitsPerMeter;
double turnSpeed = 9.0;

void ReadSettings() {
    if (settingsRead) return;
    settingsRead = true;
    const auto ini = ReadIni("Data/F4SE/Plugins/WastelandInstinct.ini");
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

// The MCM's section switches.
bool aimingOn = true, movementOn = true, perkAccuracy = true, perkEffects = true;

// Scoped weapons lock on twice as far (100 m unless changed in the ini).
bool meleeWanted = true, meleeNow = false;
double meleeLinger = 0;
constexpr double kMeleeReachMeters = 6.0;
constexpr double kMeleeLinger = 1.5;  // seconds the lock stays after the guard drops, to swing in

double Reach() {
    if (meleeNow) return kMeleeReachMeters * kUnitsPerMeter;
    return std::string_view(Scintilla::Live::WeaponType()) == "marksman" ? range * 2.0 : range;
}

bool areaShowing = false;  // the target area's circle is up

// The view holds nothing but the marker, and can go on showing its last picture once the page is empty, so it is put
// away with the marker.
void Marker(const std::string& text) {
    if (!domReady || !ViewValid()) return;
    const bool gone = text == "null";
    if (!gone) api->Show(g_view);
    api->InteropCall(g_view, "hudLock", text.c_str());
    if (!InspectShowing() && gone && !areaShowing && !DamageShowing() && !CirclesShowing() && !SpotsShowing() && !EnemyCardShowing())
        api->Hide(g_view);  // numbers and circles outlast the lock
}

// The equipped gun and the game's live copy of its aim model. The model names its owner, which proves the read is sound.
struct Gun {
    RE::TESObjectWEAP* weapon = nullptr;
    RE::TESObjectWEAP::InstanceData* instance = nullptr;
    RE::AimModel* aim = nullptr;
    std::uint32_t rounds = 0;  // in the magazine
};

// How fast the gun in hand throws its shot, in game units a second; 0 when it lands at once or cannot be told. Read
// from the game's own records, as fitted: a different barrel can fire a different thing.
double ShotSpeed(const Gun& gun) {
    if (!gun.weapon) return 0;
    const auto* ranged = gun.instance && gun.instance->rangedData ? gun.instance->rangedData : gun.weapon->weaponData.rangedData;
    const auto* ammo = gun.instance && gun.instance->ammo ? gun.instance->ammo : gun.weapon->weaponData.ammo;
    const RE::BGSProjectile* shot = ranged ? ranged->overrideProjectile : nullptr;
    if (!shot && ammo) shot = ammo->data.projectile;
    if (!shot) return 0;
    const bool instant = (shot->data.flags & 0x1) != 0;  // hitscan
    static const RE::BGSProjectile* told = nullptr;
    if (shot != told) {
        told = shot;
        spdlog::info("Lead: shot speed {:.0f}, flags {:x}{}", shot->data.speed, shot->data.flags,
            instant ? " (lands at once)" : "");
    }
    return instant ? 0 : shot->data.speed;
}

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
        out.rounds = state ? state->ammoCount : 0;
        if (out.aim && out.aim->actor != &player) {
            if (!badModelLogged) spdlog::warn("Lock-on: the aim model did not check out, spread left alone");
            badModelLogged = true;
            out.aim = nullptr;
        }
        break;
    }
    return out;
}

// Fists or anything swung: what is in the weapon hand is not a gun or something thrown.
bool Melee(RE::PlayerCharacter& player) {
    auto* process = player.currentProcess;
    auto* middleHigh = process ? process->middleHigh : nullptr;
    if (!middleHigh) return false;
    RE::BSAutoLock lock{middleHigh->equippedItemsLock};
    for (auto& equipped : middleHigh->equippedItems) {
        auto* weapon = equipped.item.object ? equipped.item.object->As<RE::TESObjectWEAP>() : nullptr;
        if (!weapon || equipped.equipIndex.index != 0) continue;
        const auto type = weapon->weaponData.type.get();
        return type != RE::WEAPON_TYPE::kGun && type != RE::WEAPON_TYPE::kGrenade && type != RE::WEAPON_TYPE::kMine;
    }
    return true;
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
    const Ranks* ranks = type == "pistol" ? &gunslinger : type == "automatic" ? &commando
        : type == "heavy" || type == "launcher" ? &heavy : &rifleman;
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

// How wide a circle the chance is measured on: a head or a limb is a smaller thing than the body.
double ZoneSize(Zone zone) { return zone == Zone::Torso ? 1.0 : zone == Zone::Head ? 0.4 : 0.45; }

struct Odds {
    double chance = 0, radius = 0;
    const char* band = "";
    std::vector<Scintilla::Accuracy::Factor> factors;
    int base = 0;
    std::array<int, Scintilla::Perks::kEffects> offers{};  // perk effects a shot could bring now, in percent
    std::string resists;                                   // the target's armour, with Awareness
};

Scintilla::Perks::Part AimedPart(Zone zone) {
    using Part = Scintilla::Perks::Part;
    return zone == Zone::Head ? Part::Head : zone == Zone::Legs ? Part::Leg : zone == Zone::Torso ? Part::Torso : Part::Arm;
}

// The number shown, checked against what happens: rounds fired with the lock on, and the hits that followed.
void LogResults(const std::vector<Scintilla::Tally::Result>& results) {
    for (const auto& r : results)
        if (++tallyLines <= 600)
            spdlog::info("Tally: {:.0f}% {} (so far {} of {} hit, {:.1f} expected)", r.chance * 100,
                r.hit ? "hit" : "missed", tally.hit, tally.fired, tally.expected);
}

// Watched every frame, locked or not: a round can land after the lock has let go or its target has died.
void TallyStep(double dt) {
    const std::uint32_t id = tally.Waiting() ? tally.Target() : held.id;
    auto* actor = id ? RE::TESForm::GetFormByID<RE::Actor>(id) : nullptr;
    auto* values = RE::ActorValue::GetSingleton();
    if (!actor || !values || !values->health) return;
    LogResults(tally.Watch(id, actor->GetActorValue(*values->health), actor->IsDead(false), dt));
}

std::optional<Odds> Judge(RE::PlayerCharacter& player, RE::Actor& target, const Point& point, double dt) {
    const Gun gun = ReadGun(player);
    if (saved.model && saved.model != gun.aim) saved.model = nullptr;  // that gun is gone, its copy with it
    if (!gun.weapon) return std::nullopt;

    if (held.timed != held.id) {
        held.timed = held.id;
        held.unsettled = 1;
        held.targetSpeed = held.targetX = held.targetY = 0;
        held.targetWas = {target.data.location.x, target.data.location.y, target.data.location.z};
    }
    // The target's movement, and how much of it goes across the view.
    const Point was = held.targetWas;
    const auto& is = target.data.location;
    held.targetSpeed = Speed(held.targetSpeed, is, held.targetWas, dt);
    if (dt > 0 && std::hypot(is.x - was.x, is.y - was.y) / kUnitsPerMeter <= 3.0) {
        held.targetX += ((is.x - was.x) / kUnitsPerMeter / dt - held.targetX) * Ease(6.0, dt);
        held.targetY += ((is.y - was.y) / kUnitsPerMeter / dt - held.targetY) * Ease(6.0, dt);
    }

    Scintilla::Accuracy::Conditions c;
    c.type = Scintilla::Live::WeaponClass();
    const auto& at = player.data.location;
    const double distance = std::hypot(point.x - at.x, point.y - at.y, point.z - (at.z + 100.0));
    c.meters = distance / kUnitsPerMeter;
    if (const double flat = std::hypot(is.x - at.x, is.y - at.y); flat > 1)
        c.across = std::abs(held.targetX * (is.y - at.y) - held.targetY * (is.x - at.x)) / flat;
    c.playerSpeed = playerSpeed;
    c.jumping = player.IsJumping();
    c.crouched = player.IsSneaking();
    c.braced = Anchored() && CurrentLean().blend >= 0.5;
    c.tight = TightSpace(player, dt);
    c.crippledArms = CrippledArms(player);
    c.perkRank = perkAccuracy ? PerkRank(player, c.type) : 0;
    c.level = player.GetLevel();
    c.perception = Perception(player);
    const auto& own = gun.aim ? (saved.model == gun.aim ? saved.data : gun.aim->aimModelData) : saved.data;
    if (gun.aim) c.sightedCone = std::max(0.0f, own.aimModelMinConeDegrees * own.aimModelConeIronSightsMultiplier);

    const PerkState perks = ReadPerks(player);
    Scintilla::Perks::Weapon hand = perks.weapon;
    const GunFacts facts = ReadGunFacts(*gun.weapon, gun.instance, gun.aim ? &own : nullptr, hand.hasScope);
    hand.hasScope = facts.scoped;
    c.scope = facts.scope;
    c.barrel = facts.barrel;
    c.breath = breathing;
    const auto aimedPart = AimedPart(held.zone);
    held.focus.Step(held.id, aimedPart, wasAiming && held.unseen == 0, dt);
    if (perkAccuracy) {
        c.perkWiden = Scintilla::Perks::RangeBonus(hand, perks.ranks);
        c.moveScale = Scintilla::Perks::MoveScale(hand, perks.ranks);
    }

    // The aim settles while the sights are on a target in view, and each round fired unsettles it again.
    if (held.gun != gun.weapon) {
        held.gun = gun.weapon;
        held.rounds = gun.rounds;
    }
    const int shots = gun.rounds < held.rounds ? static_cast<int>(std::min(held.rounds - gun.rounds, 5U)) : 0;
    held.rounds = gun.rounds;
    const double settle = Scintilla::Accuracy::SettleSeconds(c.type, c.perkRank) *
        (perkAccuracy ? Scintilla::Perks::SettleScale(hand, perks.ranks) : 1.0);
    held.unsettled = Scintilla::Accuracy::Unsettle(held.unsettled, held.unseen == 0 && wasAiming ? dt : 0.0, settle,
        shots, facts.recoil);
    c.unsettled = held.unsettled;

    c.cover = BehindCover(player, target, {static_cast<float>(point.x), static_cast<float>(point.y),
        static_cast<float>(point.z)}, dt);
    c.state = ReadTargetState(player, target, held.targetSpeed);
    c.size = CreatureSize(target);
    c.part = PartOdds(target, held.part);
    c.partName = held.zone == Zone::Head ? "head" : held.zone == Zone::Legs ? "leg"
        : held.zone == Zone::Torso ? "part" : "armshot";
    c.vatsEnhanced = hand.vatsEnhanced;
    c.stalker = hand.stalker && !player.IsInCombat();
    c.mentats = Mentats(player);

    auto* model = target.Get3D();
    const double size = (model ? std::clamp(model->worldBound.fRadius * 0.35, 10.0, 60.0) : 28.0) * ZoneSize(held.zone);

    // The cone that gives a chance, and the chance that cone really gives once held within what the game can do. Each
    // pellet of a shotgun scatters in it on its own.
    const auto cone = [&](double chance) {
        const double r = Scintilla::Accuracy::CircleFor(chance, size);
        return std::clamp(std::atan2(r, std::max(distance, 1.0)) * 180.0 / std::numbers::pi * spreadScale, 0.2, 25.0);
    };
    const auto lands = [&](double chance) {
        const double r = std::max(Scintilla::Accuracy::SpreadRadius(cone(chance), distance),
            Scintilla::Accuracy::LeastRadius(size));
        return Scintilla::Accuracy::HitChance(r, size);
    };
    const auto percent = [&](double chance) { return static_cast<int>(std::lround(lands(chance) * 100)); };

    Odds odds;
    // Points a perk adds go on after everything else has grown or shrunk the bar, but before distance.
    const auto shares = perkAccuracy
        ? Scintilla::Perks::Shares(hand, perks.ranks, aimedPart, held.focus.Ready(), Scintilla::Accuracy::Grown(c))
        : std::array<Scintilla::Perks::Share, 4>{};
    double points = 0;
    for (const auto& share : shares) points += share.points;
    const double chance = Scintilla::Accuracy::Aim(c, points);
    odds.base = Scintilla::Accuracy::Breakdown(c, odds.factors, shares, percent);

    const double degrees = cone(chance);
    odds.radius = std::max(Scintilla::Accuracy::SpreadRadius(degrees, distance), Scintilla::Accuracy::LeastRadius(size));
    // A wall in the way does its own blocking, so cover takes from the number shown and not from the spread.
    odds.chance = std::lround(percent(chance) * (c.cover ? Scintilla::Accuracy::CoverShare() : 1.0)) / 100.0;
    odds.band = Scintilla::Accuracy::RangeName(c.meters);

    // Held steady on one part, the game's own perk roll for what that part allows is made likelier.
    std::array<int, Scintilla::Perks::kEffects> wanted{};
    if (perkEffects && held.focus.Ready()) {
        const auto chances = Scintilla::Perks::Focused(hand, perks.ranks);
        for (int i = 0; i < Scintilla::Perks::kEffects; ++i)
            if (Scintilla::Perks::Allowed(static_cast<Scintilla::Perks::Effect>(i), aimedPart)) wanted[i] = chances[i];
    }
    if (std::ranges::any_of(wanted, [](int v) { return v > 0; })) {
        // Each icon shows the chance the game will really roll, raised or not.
        const auto raised = ArmEffects(wanted, hand, perks.ranks);
        const auto plain = Scintilla::Perks::Chances(hand, perks.ranks);
        for (int i = 0; i < Scintilla::Perks::kEffects; ++i)
            if (wanted[i] > 0) odds.offers[i] = raised[i] ? wanted[i] : plain[i];
    } else if (wasAiming)
        ArmEffects({}, hand, perks.ranks);

    // Awareness shows what the target's armour turns aside.
    if (perkAccuracy && perks.ranks.awareness > 0)
        if (auto* values = RE::ActorValue::GetSingleton();
            values && values->damageResistance && values->energyResistance)
            odds.resists = std::format("DR {:.0f} ER {:.0f}", target.GetActorValue(*values->damageResistance),
                target.GetActorValue(*values->energyResistance));

    if (shots > 0) {
        LogResults(tally.Fired(held.id, shots, odds.chance));
        if (tallyLines <= 600)
            // "data holds" is the gun's cone before it is written again: if it is not what was last asked, the game
            // changed it, and the spread shown is not the spread used.
            spdlog::info("Shot: {} at {:.0f}% ({}, {:.1f} m, cone asked {:.2f}, data holds {:.2f}, target size {:.0f}, "
                "crosshair {:.0f} off it, target moving {:.1f} m/s)",
                shots, odds.chance * 100, c.type, c.meters, spread ? degrees : -1.0,
                gun.aim ? gun.aim->aimModelData.aimModelMinConeDegrees : -1.0F, size, held.offCentre,
                std::hypot(held.targetX, held.targetY));
    }

    if (spread && gun.aim) {
        if (!saved.model) {
            saved.model = gun.aim;
            saved.data = gun.aim->aimModelData;
            spdlog::info("Lock-on: gun spread {:.2f} to {:.2f} degrees, sights x{:.2f}, type {}, perk rank {}, scope {:.1f}x, "
                "barrel {:.2f}, recoil {:.2f}", saved.data.aimModelMinConeDegrees, saved.data.aimModelMaxConeDegrees,
                saved.data.aimModelConeIronSightsMultiplier, c.type, c.perkRank, facts.scope, facts.barrel, facts.recoil);
        }
        SetSpread(*gun.aim, degrees);
    }
    return odds;
}

// A button the lock has a use for has its own game action switched off meanwhile: VATS on the bumper, sprint and
// sneak on the stick clicks, favourites on the D-pad. This is the game's own input layer, the one scripts use.
void BlockControls(unsigned wanted, bool still) {
    if (wanted == blocked && still == heldStill) return;
    static RE::BSTSmartPointer<RE::BSInputEnableLayer>* layer = nullptr;  // kept for good; never freed at exit
    auto* manager = RE::BSInputEnableManager::GetSingleton();
    if (!manager) return;
    if (!layer) {
        auto* made = new RE::BSTSmartPointer<RE::BSInputEnableLayer>();
        if (!manager->AllocateNewLayer(*made, "Wasteland Instinct lock-on") || !*made) { delete made; return; }
        layer = made;
        spdlog::info("Lock-on: input layer {}", (*layer)->layerID);
    }
    const auto id = (*layer)->layerID;
    constexpr auto from = RE::UserEvents::SENDER_ID::kScript;
    // In lean mode the left stick leans, and in cover a push of it leaves, so it must not walk.
    if (still != heldStill) manager->EnableUserEvent(id, RE::UserEvents::USER_EVENT_FLAG::kMovement, !still, from);
    heldStill = still;
    const auto changed = [&](PadButton b) { return ((wanted ^ blocked) & Mask(b)) != 0; };
    const auto open = [&](PadButton b) { return (wanted & Mask(b)) == 0; };
    if (changed(PadButton::LeftBumper))
        manager->EnableUserEvent(id, RE::UserEvents::USER_EVENT_FLAG::kVATS, open(PadButton::LeftBumper), from);
    if (changed(PadButton::RightStick))
        manager->EnableUserEvent(id, RE::UserEvents::USER_EVENT_FLAG::kSneaking, open(PadButton::RightStick), from);
    if (changed(PadButton::LeftStick))
        manager->EnableOtherEvent(id, RE::OtherInputEvents::OTHER_EVENT_FLAG::kSprinting, open(PadButton::LeftStick), from);
    const unsigned dpad = Mask(PadButton::Up) | Mask(PadButton::Down) | Mask(PadButton::Left) | Mask(PadButton::Right);
    if (((wanted & dpad) != 0) != ((blocked & dpad) != 0))
        manager->EnableOtherEvent(id, RE::OtherInputEvents::OTHER_EVENT_FLAG::kFavorites, (wanted & dpad) == 0, from);
    blocked = wanted;
}

void Release(const char* why) {
    modifier = false;
    RestoreSpread();
    if (held.id) spdlog::info("Lock-on: released ({})", why);
    held = Held{};
    if (markerShown) Marker("null");
    markerShown = false;
}

// The game's own auto-aim bends shots towards enemies, which would fight the lock and its accuracy. With the aiming
// section off it is put back as it was.
void SetAutoAim(bool games) {
    auto* settings = RE::GameSettingCollection::GetSingleton();
    if (!settings) return;
    constexpr std::pair<const char*, float> ours[] = {
        {"fAutoAimScreenPercentage", -1.0F},
        {"fAutoAimMaxDegrees", 0.0F},
        {"fAutoAimMaxDegrees3rdPerson", 0.0F},
    };
    static std::array<std::optional<float>, std::size(ours)> theirs;
    for (std::size_t i = 0; i < std::size(ours); ++i) {
        const auto& [name, value] = ours[i];
        auto* setting = settings->GetSetting(name);
        if (!setting) { spdlog::warn("Lock-on: game setting {} not found", name); continue; }
        if (!theirs[i]) theirs[i] = setting->GetFloat();
        setting->SetFloat(games ? *theirs[i] : value);
    }
}

// True while the aim button has the gun up, whatever it is bound to on mouse or controller.
// Reloading or firing with the button held must not drop the lock: a shot takes the gun out of its aiming state for
// a moment, so once it has been aiming, the button itself keeps it going.
bool Aiming(RE::PlayerCharacter& player) {
    const auto gun = static_cast<RE::GUN_STATE>(player.gunState);
    return gun == RE::GUN_STATE::kSighted || gun == RE::GUN_STATE::kFireSighted
        || (wasAiming && (gun == RE::GUN_STATE::kReloading || Scintilla::Live::ReadPadAim().aim
            || (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0));
}

RE::ThirdPersonState* ThirdPerson() {
    auto* camera = RE::PlayerCamera::GetSingleton();
    if (!camera || !camera->currentState || camera->currentState->id.get() != RE::CameraStates::k3rdPerson) return nullptr;
    return static_cast<RE::ThirdPersonState*>(camera->currentState.get());
}

// Where a part's bone is, as the creature's body part data names it.
std::optional<Point> Bone(RE::Actor& actor, int type) {
    auto* model = actor.Get3D();
    auto* race = actor.race;
    if (!model || type < 0 || !race || !race->bodyPartData) return std::nullopt;
    const auto* part = race->bodyPartData->partArray[type];
    if (!part || part->nodeName.empty()) return std::nullopt;
    const auto* node = model->GetObjectByName(part->nodeName);
    if (!node) return std::nullopt;
    const auto& at = node->world.translate;
    return Point{at.x, at.y, at.z};
}

std::optional<Point> HeadBone(RE::Actor& actor) {
    using Part = RE::BGSBodyPartData::PartType;
    if (auto head = Bone(actor, Part::Head1)) return head;
    return Bone(actor, Part::Head2);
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
                const Point torso{at.x, at.y, at.z};
                const auto head = HeadBone(actor);
                return head ? Chest(torso, *head, actor.data.location.z) : torso;
            }
        }
    }
    if (used) *used = "model centre";
    const auto& centre = model->worldBound.center;
    return Point{centre.x, centre.y, centre.z};
}

// A bone by name, whether or not the skeleton has a node of its own for it: most live only in the flattened array.
std::optional<Point> Joint(RE::NiAVObject& object, const RE::BSFixedString& name, int depth = 0) {
    static const REL::Relocation<std::uintptr_t> tree{ RE::VTABLE::BSFlattenedBoneTree[0] };
    if (object.name == name) {
        const auto& at = object.world.translate;
        return Point{at.x, at.y, at.z};
    }
    if (*reinterpret_cast<const std::uintptr_t*>(&object) == tree.address()) {
        const auto& bones = static_cast<RE::BSFlattenedBoneTree&>(object);
        for (int i = 0; bones.bone && i < bones.boneCount && i < 1024; ++i)
            if (bones.bone[i].name == name) {
                const auto& at = bones.bone[i].world.translate;
                return Point{at.x, at.y, at.z};
            }
    }
    if (auto* node = object.IsNode(); node && depth < 12)
        for (auto& child : node->children)
            if (child)
                if (auto found = Joint(*child, name, depth + 1)) return found;
    return std::nullopt;
}

// An arm is aimed at its elbow and a leg at its knee. Nothing for a part, or a creature, without those joints.
std::optional<Point> PartJoint(RE::Actor& actor, int type) {
    using Part = RE::BGSBodyPartData::PartType;
    const auto any = [&](std::initializer_list<int> types) { return std::ranges::find(types, type) != types.end(); };
    const char* name = any({Part::LeftArm1, Part::LeftArm2}) ? "LArm_ForeArm1"
        : any({Part::RightArm1, Part::RightArm2}) ? "RArm_ForeArm1"
        : any({Part::LeftLeg1, Part::LeftLeg2, Part::LeftLeg3}) ? "LLeg_Calf"
        : any({Part::RightLeg1, Part::RightLeg2, Part::RightLeg3}) ? "RLeg_Calf" : nullptr;
    auto* model = actor.Get3D();
    if (!name || !model) return std::nullopt;
    return Joint(*model, RE::BSFixedString{name});
}

// Where to aim for a part: its elbow or knee, else its bone, with the head's lifted into the head.
std::optional<Point> PartPoint(RE::Actor& actor, int type) {
    auto point = Bone(actor, type);
    using Part = RE::BGSBodyPartData::PartType;
    if (!point) return point;
    if (auto joint = PartJoint(actor, type)) return joint;
    if ((type != static_cast<int>(Part::Head1) && type != static_cast<int>(Part::Head2))) return point;
    const auto torso = Bone(actor, Part::Torso) ? Bone(actor, Part::Torso) : Bone(actor, Part::COM);
    if (torso && Upright(*torso, *point)) point->z += kHeadLift;
    return point;
}

// Which of the creature's parts a zone means, or nothing if it has none. `right` is the camera's right, so the
// arm picked is the one seen on that side; the leg is the nearer one.
std::optional<int> PartFor(RE::Actor& actor, Zone zone, const Point& right, const Point& eye) {
    using Part = RE::BGSBodyPartData::PartType;
    const auto first = [&](std::initializer_list<int> types) {
        for (const int type : types)
            if (PartPoint(actor, type)) return type;
        return -1;
    };
    const auto pick = [&](int a, int b, auto better) -> std::optional<int> {
        if (a < 0) return b < 0 ? std::nullopt : std::optional<int>(b);
        if (b < 0) return a;
        return better(*PartPoint(actor, b), *PartPoint(actor, a)) ? b : a;
    };
    const auto across = [&](const Point& p) { return (p.x - eye.x) * right.x + (p.y - eye.y) * right.y; };
    const auto away = [&](const Point& p) { return std::hypot(p.x - eye.x, p.y - eye.y, p.z - eye.z); };
    if (zone == Zone::Torso) return -1;
    if (zone == Zone::Head) {
        const int head = first({Part::Head1, Part::Head2});
        return head < 0 ? std::nullopt : std::optional<int>(head);
    }
    if (zone == Zone::Legs)
        return pick(first({Part::LeftLeg1, Part::LeftLeg2, Part::LeftLeg3}),
            first({Part::RightLeg1, Part::RightLeg2, Part::RightLeg3}),
            [&](const Point& p, const Point& q) { return away(p) < away(q); });
    const int leftArm = first({Part::LeftArm1, Part::LeftArm2}), rightArm = first({Part::RightArm1, Part::RightArm2});
    const bool screenRight = zone == Zone::RightArm;
    return pick(leftArm, rightArm,
        [&](const Point& p, const Point& q) { return screenRight ? across(p) > across(q) : across(p) < across(q); });
}

const char* ZoneName(Zone zone) {
    switch (zone) {
        case Zone::Head: return "head";
        case Zone::Legs: return "leg";
        case Zone::LeftArm:
        case Zone::RightArm: return "arm";
        default: return "torso";
    }
}

// Trigger boxes and acoustic spaces are invisible, but the ray hits them, and they fill doorways and windows.
bool Invisible(const RE::TESObjectREFR& ref) {
    if (ref.extraList && ref.extraList->HasType(RE::EXTRA_DATA_TYPE::kPrimitive)) return true;
    const auto* base = ref.GetObjectReference();
    return base && base->GetFormType() == RE::ENUM_FORM_ID::kASPC;
}

// One ray on the line-of-sight layer. Only scenery blocks it: the player's own body, other actors and invisible volumes
// are stepped past, never taken as proof of a clear view.
bool Clear(RE::PlayerCharacter& player, RE::TESObjectREFR* target, const Point& from, const Point& to, std::string* why,
    double* blockedAt = nullptr) {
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
        if (target && (ref == target || (1.0 - at) * length <= kNearTarget)) return true;
        const bool body = ref && (ref == &player || ref->As<RE::Actor>());
        if (!body && !(ref && Invisible(*ref))) {
            if (why) {
                const auto* base = ref ? ref->GetObjectReference() : nullptr;
                *why = std::format("'{}' ref {:08X} {} at {:.1f} of {:.1f} m", hit ? hit->name.c_str() : "",
                    ref ? ref->GetFormID() : 0, base ? base->GetFormTypeString() : "none",
                    at * length / kUnitsPerMeter, length / kUnitsPerMeter);
            }
            if (blockedAt) *blockedAt = at * length;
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
    if (Clear(player, &target, eye, point, why) || Clear(player, &target, eye, upper, nullptr)) return true;
    auto* model = player.Get3D();
    const auto* node = model ? model->GetObjectByName("HEAD") : nullptr;
    if (!node) return false;
    const auto& at = node->world.translate;
    const Point head{at.x, at.y, at.z};
    return Clear(player, &target, head, point, nullptr) || Clear(player, &target, head, upper, nullptr);
}

bool Valid(RE::PlayerCharacter& player, RE::Actor& actor) {
    return &actor != &player && !actor.IsDisabled() && !actor.IsDead(false) && actor.GetHostileToActor(&player);
}

// Width over height of what the camera draws.
double Aspect(const RE::NiCamera& camera) {
    const auto& m = camera.worldToCam;
    const double wide = std::hypot(m[0][0], m[0][1], m[0][2]), high = std::hypot(m[1][0], m[1][1], m[1][2]);
    return wide > 0 && high > 0 ? high / wide : 16.0 / 9.0;
}

// How far from the middle of the screen a place shows, for the target area.
double OffMiddle(const Point& p) {
    const auto* camera = RE::Main::WorldRootCamera();
    if (!camera) return kOffScreen;
    const auto& m = camera->worldToCam;
    const auto row = [&](int i) { return m[i][0] * p.x + m[i][1] * p.y + m[i][2] * p.z + m[i][3]; };
    const double depth = row(3);
    if (depth <= 1e-4) return kOffScreen;
    return AreaOff((row(0) / depth + 1.0) / 2.0, (1.0 - row(1) / depth) / 2.0, Aspect(*camera));
}

// The angle from the middle of the view out to the edge of the target area.
double AreaAngle(const RE::NiCamera& camera) {
    const auto& m = camera.worldToCam;
    const double wide = std::hypot(m[0][0], m[0][1], m[0][2]), high = std::hypot(m[1][0], m[1][1], m[1][2]);
    if (!(wide > 0 && high > 0)) return 0.5;
    return std::atan(areaSize * std::hypot(1.0 / wide, 1.0 / high));
}

// Firing round a corner unseen: no lock, and the rounds go anywhere within the target area. The circle shows while
// they fire, and the rounds in the gun before and after are written down.
void BlindFire(RE::PlayerCharacter& player, const RE::NiCamera& camera, bool trigger, double dt) {
    static double showing = 0, check = -1;
    static bool was = false;
    static int told = 0, shots = 0;
    const Gun gun = ReadGun(player);
    // A round fewer than last frame is a shot gone, which lets the trigger go for a single shot gun.
    static std::uint32_t rounds = 0;
    static const void* last = nullptr;
    static double watched = 0;  // when it was last watched; a round spent since an earlier time in cover says nothing
    const double seen = static_cast<double>(GetTickCount64()) / 1000.0;
    if (gun.weapon && gun.weapon == last && gun.rounds < rounds && seen - watched < 0.3) {
        ShotGone();
        if (shots < 60) { ++shots; spdlog::info("Blind fire: a shot, {} left", gun.rounds); }
    }
    watched = seen;
    last = gun.weapon;
    rounds = gun.rounds;
    if (!gun.weapon || !gun.aim) return;
    if (!saved.model) {
        saved.model = gun.aim;
        saved.data = gun.aim->aimModelData;
    }
    const double degrees = AreaAngle(camera) * 180.0 / std::numbers::pi;
    SetSpread(*gun.aim, degrees);
    showing = trigger ? 1.5 : std::max(0.0, showing - dt);
    if (showing > 0 && !Scintilla::Live::LatestNativeHud().hidden) areaDrawn = AreaRadius(areaSize, Aspect(camera));
    static double heldFor = 0;
    static int fired = 0, lifted = 0;
    if (trigger) {
        if (!was) { heldFor = 0; fired = shots; }
        heldFor += dt;
    } else if (was && lifted < 40) {
        ++lifted;
        spdlog::info("Blind fire: trigger let go after {:.1f} s, {} shots", heldFor, shots - fired);
    }
    if (trigger && !was && told < 40 && check < 0) {
        ++told;
        check = 1.0;
        spdlog::info("Blind fire: trigger pulled, {} in the gun, cone {:.1f} degrees, gun state {}", gun.rounds, degrees,
            static_cast<int>(player.gunState));
    }
    was = trigger;
    if (check > 0 && (check -= dt) <= 0) {
        check = -1;
        spdlog::info("Blind fire: a second on, {} in the gun, gun state {}", gun.rounds,
            static_cast<int>(player.gunState));
    }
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
        out.push_back({actor->GetFormID(), AnglesTo(eye, *point), distance, OffMiddle(*point)});
    }
    return out;
}

void Take(RE::PlayerCharacter& player, std::uint32_t id) {
    held.id = id;
    held.unseen = 0;
    held.zone = Zone::Torso;
    held.part = -1;
    held.offset = {};
    held.wander = {};
    held.yaw = player.data.angle.z;
    held.pitch = player.data.angle.x;
    held.first = true;
    const char* used = "no model";
    if (auto* actor = RE::TESForm::GetFormByID<RE::Actor>(id)) AimPoint(*actor, &used);
    spdlog::info("Lock-on: target {:08X} (aim point {})", id, used);
    if (remembered.left > 0 && remembered.id == id) {
        modifier = held.committed = true;
        held.zone = remembered.zone;
        held.part = remembered.part;
        spdlog::info("Lock-on: still aiming at the {}", ZoneName(held.zone));
    }
    remembered.left = 0;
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
        // How wide the spread circle looks: a point one radius to the camera's right, projected the same way.
        const double length = std::hypot(m[0][0], m[0][1], m[0][2]);
        if (length > 0) {
            const Point side{p.x + m[0][0] / length * odds->radius, p.y + m[0][1] / length * odds->radius,
                             p.z + m[0][2] / length * odds->radius};
            const auto at = [&](int i) { return m[i][0] * side.x + m[i][1] * side.y + m[i][2] * side.z + m[i][3]; };
            if (at(3) > 1e-4) extra = std::format(",\"r\":{:.4f}", std::abs((at(0) / at(3) + 1.0) / 2.0 - x));
        }
        extra += std::format(",\"hit\":{},\"fb\":{},\"f\":[", static_cast<int>(std::lround(odds->chance * 100)), odds->base);
        const char* comma = "";
        for (const auto& f : odds->factors) {
            extra += std::format("{}[\"{}\",{},{}]", comma, f.name, f.sign, f.delta);
            comma = ",";
        }
        extra += "],\"fx\":[";
        comma = "";
        for (int i = 0; i < Scintilla::Perks::kEffects; ++i)
            if (odds->offers[i] > 0) {
                extra += std::format("{}[\"{}\",{}]", comma,
                    Scintilla::Perks::Name(static_cast<Scintilla::Perks::Effect>(i)), odds->offers[i]);
                comma = ",";
            }
        extra += "]";
        if (!odds->resists.empty()) extra += std::format(",\"res\":\"{}\"", odds->resists);
    }
    extra += std::format(",\"orb\":{},\"ring\":{},\"pct\":{},\"view\":{},\"zone\":{}", showOrb ? 1 : 0, showRing ? 1 : 0,
        aimPercent && showOdds ? percentPlace * 45 : -1, panelView, panelZone);
    extra += std::format(",\"a\":{:.2f},\"oa\":{:.2f},\"ra\":{:.2f},\"ta\":{:.2f}", coneOpacity, orbOpacity, ringOpacity, textOpacity);
    if (held.committed) extra += std::format(",\"held\":true,\"part\":\"{}\"", ZoneName(held.zone));
    Marker(std::format("{{\"x\":{:.4f},\"y\":{:.4f}{}}}", x, y, extra));
    markerShown = true;
}

// The target area's circle, sent only when it changes.
void ShowArea() {
    static std::string shown;
    static std::uint64_t at = 0;
    std::string next = "null";
    if (areaDrawn > 0 && areaOpacity > 0) next = std::format("{{\"r\":{:.4f},\"a\":{:.2f}}}", areaDrawn, areaOpacity);
    areaShowing = next != "null";
    if (!domReady || !ViewValid()) return;
    // Said again now and then: the view can have been put away by something else since.
    const auto now = GetTickCount64();
    if (next == shown && (!areaShowing || now - at < 500)) return;
    const bool went = next == "null" && !shown.empty() && shown != "null";
    shown = next;
    at = now;
    if (areaShowing) api->Show(g_view);
    api->InteropCall(g_view, "hudArea", next.c_str());
    if (!InspectShowing() && went && !markerShown && !DamageShowing() && !CirclesShowing() && !SpotsShowing() && !EnemyCardShowing())
        api->Hide(g_view);
}

void Frame(RE::PlayerCharacter& player, double dt) {
    ReadSettings();
    EffectsStep(dt);
    shoulder.Step(dt);
    if (!enabled || !session || !options.live) { Release("off"); return; }

    playerSpeed = Speed(playerSpeed, player.data.location, playerWas, dt);
    const bool aiming = Aiming(player);
    wasAiming = aiming;
    const auto pad = Scintilla::Live::ReadPadAim();
    static int told = 0;
    if ((pad.buttons & ~padButtons) != 0 && player.GetWeaponMagicDrawn() && told < 200) {
        ++told;
        spdlog::info("Pad: pressed {:04x} (aiming {}, third person {}, swap bit {:04x})", pad.buttons & ~padButtons,
            aiming, ThirdPerson() != nullptr, Mask(binds.swap));
    }
    padButtons = pad.buttons;
    const bool melee = player.GetWeaponMagicDrawn() && Melee(player);
    if (melee != meleeNow) { Release("weapon changed"); meleeLinger = 0; }
    meleeNow = melee;
    // With fists or a melee weapon the guard (LT) is what locks, and swinging keeps an existing lock alive.
    const bool guard = melee && meleeWanted && (pad.aim || (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0);
    if (guard || (melee && held.id && pad.attack)) meleeLinger = kMeleeLinger;
    else meleeLinger = melee && meleeWanted ? std::max(0.0, meleeLinger - dt) : 0.0;
    const bool blind = CoverBlindFire();
    const bool locking = aimingOn && !blind && (melee ? meleeLinger > 0
        : binds.lock == PadButton::Aim ? aiming : (pad.buttons & Mask(binds.lock)) != 0);
    const bool pressed = locking && !wasLocking;
    wasLocking = locking;
    if (!locking) {
        Release("aim released");
        remembered.left = 0;
        aimedAway = 0;
        waitForStick = false;
    } else
        remembered.left = std::max(0.0, remembered.left - dt);
    // With a scope up, holding the left stick click holds the breath.
    const bool scoped = !melee && ScopedGun(player);
    const bool stick = (pad.buttons & Mask(PadButton::LeftStick)) != 0;
    const bool breathButton = stick || (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
    const bool sniper = perkAccuracy && breathButton && ReadPerks(player).ranks.sniper >= 1;
    breathing = BreathStep(player, scoped && locking && aiming && held.id, breathButton, sniper, dt);
    // One press holds the target under the lock, the next lets it go. Where that button also holds the breath, a short
    // press does it on letting go, so a long one is left to the breathing.
    const bool shared = scoped && binds.hold == PadButton::LeftStick;
    const bool holdPad = (pad.buttons & Mask(binds.hold)) != 0, holdKey = (GetAsyncKeyState('Q') & 0x8000) != 0;
    const bool holdDown = (holdPad && !shared) || holdKey;
    bool toggle = holdDown && !holdWasDown;
    if (shared) {
        if (holdPad) tapFor += dt;
        else {
            toggle = toggle || (tapFor > 0 && tapFor < kBreathAfter);
            tapFor = 0;
        }
    } else
        tapFor = 0;
    if (toggle && held.id && !melee) modifier = !modifier;
    holdWasDown = holdDown;
    swapWas = swapButton;
    swapButton = (pad.buttons & Mask(binds.swap)) != 0;

    auto* state = ThirdPerson();
    auto* camera = RE::Main::WorldRootCamera();
    if (!state || !camera) { Release("not in third person"); return; }
    if (BlockingMenu()) {
        if (markerShown) Marker("null");
        markerShown = false;
        return;
    }

    if (locking && !Scintilla::Live::LatestNativeHud().hidden) areaDrawn = AreaRadius(areaSize, Aspect(*camera));
    if (blind)
        BlindFire(player, *camera, (pad.attack && !(pad.buttons & 0x0200)) || (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0, dt);

    // While aiming or locking, the swap button moves the camera to the other shoulder.
    lockingThirdPerson = aiming || locking;
    const Point ahead{camera->worldToCam[0][0], camera->worldToCam[0][1], 0};
    const double across = std::hypot(ahead.x, ahead.y);
    const double side = across > 0 ? ((camera->world.translate.x - player.data.location.x) * ahead.x +
                                      (camera->world.translate.y - player.data.location.y) * ahead.y) / across : 0;
    if (movementOn && lockingThirdPerson && swapButton && !swapWas) {
        shoulder.Toggle();
        shoulderReport = 1.0;
        spdlog::info("Lock-on: shoulder {} (camera was {:.1f} to the right)",
            shoulder.Swapped() ? "swapped" : "swapped back", side);
    } else if (shoulderReport > 0 && (shoulderReport -= dt) <= 0)
        spdlog::info("Lock-on: camera now {:.1f} to the right", side);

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

    if (!locking) return;
    if (!player.GetWeaponMagicDrawn()) { Release("weapon holstered"); return; }

    // With nothing locked, keep looking while the aim is held, so something that comes into view is picked up.
    if (!held.id) {
        if (waitForStick) {
            if (std::hypot(pad.x, pad.y) >= StickFlick::kRelease) return;
            waitForStick = false;
        }
        if (!looking) return;
        const double needed = SnapSeconds(Perception(player), PerkRank(player, Scintilla::Live::WeaponClass()));
        std::vector<Candidate> noticed;
        bool stillThere = false;  // the one aimed away from, not yet out of the area
        std::size_t inArea = 0;
        for (const auto& c : inView) {
            if (c.off <= areaSize) {
                ++inArea;
                if (c.id == aimedAway) { stillThere = true; continue; }
            }
            if (notice.Ready(c.id, needed)) noticed.push_back(c);
        }
        if (!stillThere) aimedAway = 0;
        const auto picked = PickInitial(noticed, areaSize, Reach());
        if (!picked) {
            if (pressed) spdlog::info("Lock-on: nothing to lock ({} in view, {} in the target area, {} noticed, {} out of "
                "sight{}{})", inView.size(), inArea, noticed.size(), hidden, blocker.empty() ? "" : "; nearest ", blocker);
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
    if (held.unseen > kLostSightSeconds) {
        if (held.committed) remembered = {held.id, held.zone, held.part, kRememberPartSeconds};
        Release("out of sight");
        return;
    }
    if (std::hypot(point->x - eye.x, point->y - eye.y, point->z - eye.z) > Reach() * 1.2) { Release("out of range"); return; }

    // Anything that moved the view since last frame was the player pushing the mouse or stick.
    const double pushed = held.first ? 0.0 : Wrap(player.data.angle.z - held.yaw) + state->freeRotation.x;
    const double pitched = held.first ? 0.0 : player.data.angle.x - held.pitch + state->freeRotation.y;
    held.first = false;
    state->freeRotation.x = 0;
    state->freeRotation.y = 0;
    if (modifier != held.committed) {
        held.committed = modifier;
        held.flick.Reset();
        held.pitchFlick.Reset();
        if (!modifier) { held.zone = Zone::Torso; held.part = -1; }
        spdlog::info("Lock-on: target {}", modifier ? "held" : "let go for switching");
    }
    // A controller is read from the stick itself: the game slows look input while aiming, too much to tell a flick from it.
    const bool stickMoved = std::hypot(pad.x, pad.y) >= StickFlick::kRelease;
    if (held.committed) {
        Push push = held.parts.Feed(pad.x, pad.y);
        if (!stickMoved) {
            if (const int across = held.flick.Feed(pushed, dt)) push = across > 0 ? Push::Right : Push::Left;
            else if (const int down = held.pitchFlick.Feed(pitched, dt)) push = down > 0 ? Push::Down : Push::Up;
        }
        if (push != Push::None) {
            const Zone next = Step(held.zone, push);
            const Point right{m[0][0], m[0][1], 0};
            if (const auto part = PartFor(*target, next, right, eye)) {
                held.zone = next;
                held.part = *part;
                spdlog::info("Lock-on: aiming at the {} (part {}, {})", ZoneName(next), *part,
                    PartJoint(*target, *part) ? "elbow or knee" : "its bone");
            } else
                spdlog::info("Lock-on: this creature has no {} to aim at", ZoneName(next));
        }
        held.stick.Feed(pad.x, dt);  // so letting go of the bumper with the stick over does not switch
    } else {
        held.parts.Feed(pad.x, pad.y);
        int direction = held.stick.Feed(pad.x, dt);
        if (std::abs(pad.x) >= StickFlick::kRelease) held.flick.Reset();
        else if (const int mouse = held.flick.Feed(pushed, dt)) direction = mouse;
        if (direction) {
            auto candidates = Candidates(player, eye, view);
            std::erase_if(candidates, [](const Candidate& c) { return c.id != held.id && c.off > areaSize; });
            if (const auto next = PickSwitch(candidates, held.id, direction)) {
                const Flick flick = held.flick;  // keep the cooldowns across the switch
                const StickFlick stick = held.stick;
                Take(player, *next);
                held.flick = flick;
                held.stick = stick;
                held.first = false;
                if (auto* other = RE::TESForm::GetFormByID<RE::Actor>(held.id)) {
                    target = other;
                    if (const auto p = AimPoint(*other)) {
                        held.offset = {point->x - p->x, point->y - p->y, point->z - p->z};
                        point = p;
                    }
                }
            }
        }
    }

    // Aiming away from the target, as against flicking to another, breaks the lock. The bumper's hold keeps it, the
    // stick being busy with body parts then.
    if (!held.committed) {
        const bool onPad = pad.aim || pad.buttons != 0 || stickMoved;  // the mouse's turning is not read then
        const double off = held.wander.Feed(pad.x, pad.y, onPad ? 0.0 : pushed, onPad ? 0.0 : pitched, dt);
        if (off > AreaAngle(*camera)) {
            aimedAway = held.id;
            waitForStick = true;
            Release("aimed away");
            return;
        }
    } else
        held.wander = {};

    // The aim flows from the torso out to the chosen part and back.
    const auto part = PartPoint(*target, held.part);
    const Point wanted = part ? Point{part->x - point->x, part->y - point->y, part->z - point->z} : Point{};
    const double glide = Ease(kPartGlide, dt);
    held.offset.x += (wanted.x - held.offset.x) * glide;
    held.offset.y += (wanted.y - held.offset.y) * glide;
    held.offset.z += (wanted.z - held.offset.z) * glide;
    point = Point{point->x + held.offset.x, point->y + held.offset.y, point->z + held.offset.z};

    // Undo the push, then close part of the gap between where the camera looks and the target.
    const double share = Ease(turnSpeed, dt);
    // A slow shot is sent ahead of a moving target. The marker stays on the part being aimed at.
    Point aim = *point;
    if (leadShots && !melee && held.timed == held.id && Scintilla::Live::HeldThrowsSlowly()) {
        const auto& at = player.data.location;
        aim = Lead(*point, held.targetX * kUnitsPerMeter, held.targetY * kUnitsPerMeter,
            {at.x, at.y, at.z + 100.0F}, ShotSpeed(ReadGun(player)));
    }
    const Angles want = AnglesTo(eye, aim);
    // How far the crosshair is off the part itself, for the log.
    const Angles on = AnglesTo(eye, *point);
    held.offCentre = std::hypot(Wrap(on.yaw - view.yaw) * std::cos(on.pitch), on.pitch - view.pitch) *
        std::hypot(point->x - eye.x, point->y - eye.y, point->z - eye.z);
    // The target's own movement is kept up with, not chased. Its body is followed, not the glide from part to part.
    const auto& stands = player.data.location;
    const Angles keep = held.follow.Step(held.id,
        eye, {point->x - held.offset.x, point->y - held.offset.y, point->z - held.offset.z},
        {stands.x, stands.y, stands.z}, dt);
    const double baseYaw = pushed == 0.0 ? player.data.angle.z : held.yaw;
    const double basePitch = pitched == 0.0 ? player.data.angle.x : held.pitch;
    held.yaw = baseYaw + Wrap(want.yaw - view.yaw) * share + keep.yaw;
    held.pitch = std::clamp(basePitch + (want.pitch - view.pitch) * share + keep.pitch, -1.5, 1.5);
    player.data.angle.z = static_cast<float>(held.yaw);
    player.data.angle.x = static_cast<float>(held.pitch);
    // A swing has no spread or hit chance to show.
    const auto odds = melee ? std::nullopt : Judge(player, *target, *point, dt);
    ShowMarker(*camera, *point, odds);
}

// The chosen shoulder is applied once the game has placed its third-person camera: the camera's node is moved straight
// across, after the game's own framing and wall checks, without touching where it looks.
constexpr double kCoverReach = 120.0, kChestUp = 85.0;  // until one is seen in the open; and where to measure to
using CameraFn = void (*)(RE::ThirdPersonState*, RE::BSTSmartPointer<RE::TESCameraState>&);
REL::Relocation<CameraFn> cameraOriginal;
RE::NiPoint3 gamePlace, ourPlace;  // where the game had the camera, and where it was last moved to
bool placed = false;

// The game fades out anyone the camera comes close to, and in cover that is them: they went see-through and vanished.
// Its settings for that are turned right down while the camera is in close for cover or a lean, and put back after.
void HoldFade(bool on) {
    struct Fade { const char* name; float held; RE::Setting* setting = nullptr; float usual = 0; };
    static std::array<Fade, 3> fades{{{"fActorFadeOutBoundMax:Camera", 0.0F}, {"fActorFadeOutLimit:Camera", -100.0F},
        {"fMinTimeInvisible:Camera", 0.0F}}};
    static bool sought = false, holding = false;
    if (on == holding) return;
    if (!sought) {
        sought = true;
        for (auto& fade : fades) {
            auto* setting = IniSetting(fade.name);
            if (!setting || setting->GetType() != RE::Setting::SETTING_TYPE::kFloat) {
                spdlog::warn("Cover camera: the game's {} was not found", fade.name);
                continue;
            }
            fade.setting = setting;
            spdlog::info("Cover camera: {} is {:.2f}, held at {:.0f} in close", fade.name, setting->GetFloat(), fade.held);
        }
    }
    for (auto& fade : fades) {
        if (!fade.setting) continue;
        if (on) {
            fade.usual = fade.setting->GetFloat();
            fade.setting->SetFloat(fade.held);
        } else {
            fade.setting->SetFloat(fade.usual);
        }
    }
    holding = on;
}

// In cover the camera is set from their head, not from wherever the game has drawn it in by the wall, so they stay in
// the picture however they stand or lean. `usual` is where it would be, `across` and `ahead` the picture's right and way.
RE::NiPoint3 CoverPlace(RE::PlayerCharacter& player, const RE::NiPoint3& usual, const Cam::At& across,
    const Cam::At& ahead, double side, double back, bool covering, double step, double now) {
    static double blend = 0, over = 1, cornerSide = 0, after = 0, out = 0;
    static Cam::Room room;
    static std::array<double, 3> head{};
    static bool known = false;
    static int notes = 0;
    static double noted = 0;
    blend += ((covering ? 1.0 : 0.0) - blend) * Ease(covering ? 8.0 : 6.0, step);
    if (!covering && blend < 0.01) {
        blend = 0;
        cornerSide = 0;
        after = out = 0;
        known = false;
        room.Reset();
        return usual;
    }
    // The head against the feet, followed closely but not every twitch of it.
    std::array<double, 3> seen{0, 0, player.IsSneaking() ? Cam::kHeadCrouched : Cam::kHeadStanding};
    const auto found = HeadFromFeet();
    if (const auto at = found)
        seen = {std::clamp((*at)[0], -80.0, 80.0), std::clamp((*at)[1], -80.0, 80.0), std::clamp((*at)[2], 30.0, 130.0)};
    if (!known) head = seen;
    for (int i = 0; i < 3; ++i) head[i] += (seen[i] - head[i]) * Ease(12.0, step);
    // Which shoulder: a lean's; else that of the corner they face, kept while they are by it; else their usual one.
    const auto lean = CurrentLean();
    if (const auto corner = CoverCorner()) {
        const double on = corner->first * across[0] + corner->second * across[1];
        if (std::abs(on) > 0.3) cornerSide = on > 0 ? 1.0 : -1.0;
    } else {
        cornerSide = 0;
    }
    const double wanted = lean.blend > 0.2 ? lean.side : cornerSide != 0 ? cornerSide : side >= 0 ? 1.0 : -1.0;
    if (!known) over = wanted;
    over += (wanted - over) * Ease(6.0, step);
    known = true;

    const auto& feet = player.data.location;
    const Cam::At from{feet.x + head[0], feet.y + head[1], feet.z + head[2]};
    // The head as drawn has leant already; only a head that is not found needs the lean added to it.
    double wide = 1.0;
    std::optional<double> shown;  // where their head was in the last picture, -1 for its left edge to 1 for its right
    if (const auto* view = RE::Main::WorldRootCamera()) {
        const auto& m = view->worldToCam;
        const double right = std::hypot(m[0][0], m[0][1], m[0][2]), onward = std::hypot(m[3][0], m[3][1], m[3][2]);
        if (right > 0 && onward > 0) wide = onward / right;
        const auto row = [&](int i) { return m[i][0] * from[0] + m[i][1] * from[1] + m[i][2] * from[2] + m[i][3]; };
        if (row(3) > 5.0) shown = row(0) / row(3);
    }
    if (covering && blend > 0.9 && shown && out > 0) after = Cam::After(after, *shown, wide, out);
    Cam::At there = Cam::FromHead(from, ahead, across, back, over, found ? 0.0 : lean.offset * lean.blend, wide);
    there[0] += across[0] * after;
    there[1] += across[1] * after;
    const double length = std::hypot(there[0] - from[0], there[1] - from[1], there[2] - from[2]);
    const auto point = [](const Cam::At& p) {
        return RE::NiPoint3{static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
    };
    const auto hit = WallDistance(player, point(from), point(there));
    out = room.Step(hit, length, now, step);
    const auto place = point(Cam::Within(from, there, out));
    if (covering && blend > 0.99 && notes < 40 && now - noted > 3.0) {
        ++notes;
        noted = now;
        spdlog::info("Cover camera: head {:.0f},{:.0f},{:.0f} from their feet, shoulder {:.1f}, {:.0f} back of {:.0f}, "
            "picture {:.2f} wide, head seen at {:.2f}, moved {:.0f} after it{}{}", head[0], head[1], head[2], over, out,
            length, wide, shown.value_or(9.0), after, player.IsSneaking() ? ", crouched" : "",
            lean.blend > 0.9 ? ", leaning" : "");
    }
    return usual + (place - usual) * static_cast<float>(blend);
}

// Looking an item over: the camera goes over the shoulder to where it is held, looking the way it already was. The room
// behind them is looked for once, as it begins: looked for each frame, it shook the camera in and out.
RE::NiPoint3 LookPlace(RE::PlayerCharacter& player, const RE::NiPoint3& usual, const Cam::At& across,
    const Cam::At& ahead) {
    static std::optional<double> room;
    const auto item = InspectCamera();
    if (!item || item->blend <= 0) {
        room.reset();
        return usual;
    }
    const auto& feet = player.data.location;
    const Cam::At chest{feet.x, feet.y, feet.z + (player.IsSneaking() ? 60.0 : 95.0)};
    const auto at = [&](double zoom) {
        const double away = Scintilla::Inspect::kCameraBack * zoom;
        return Cam::At{item->hx - ahead[0] * away + across[0] * item->right,
            item->hy - ahead[1] * away + across[1] * item->right,
            item->hz - ahead[2] * away + Scintilla::Inspect::kCameraUp};
    };
    const auto point = [](const Cam::At& p) {
        return RE::NiPoint3{static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
    };
    if (!room) {
        const auto farthest = at(Scintilla::Inspect::kFarthest);
        const auto hit = WallDistance(player, point(chest), point(farthest));
        room = hit ? std::max(*hit - Cam::kMargin, 45.0) : 1e9;
        spdlog::info("Inspect camera: {} behind them", hit ? std::format("{:.0f} of room", *room) : "nothing");
    }
    const auto place = point(Cam::Within(chest, at(item->zoom), *room));
    return usual + (place - usual) * static_cast<float>(item->blend);
}

// All the camera work is here, so that no two things move it. The game places its third-person camera; then, in turn:
// their shoulder, a step back at ease, a lean, cover, and looking an item over, each taking over from the one before.
void ShiftCamera() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* third = RE::PlayerCamera::GetSingleton();
    const auto* view = RE::Main::WorldRootCamera();
    auto* root = third ? third->cameraRoot.get() : nullptr;
    if (!player || !view || !root) return;
    // Still where it was put means the game has not placed it again; moving it twice would walk it away.
    if (!placed || root->local.translate != ourPlace) gamePlace = root->local.translate;
    else root->local.translate = gamePlace;
    const double x = view->worldToCam[0][0], y = view->worldToCam[0][1];
    const double length = std::hypot(x, y);
    if (length <= 0) return;
    const double side =
        ((gamePlace.x - player->data.location.x) * x + (gamePlace.y - player->data.location.y) * y) / length;
    double shift = shoulder.Shift(side);
    // Relaxed, the camera sits a little further back. It eases there and back, and stops short of anything behind.
    static double relaxed = 0, clock = 0;
    static std::chrono::steady_clock::time_point last{};
    const auto now = std::chrono::steady_clock::now();
    const double step = std::clamp(std::chrono::duration<double>(now - last).count(), 0.0, 0.1);
    last = now;
    clock += step;
    const bool covering = InCover();
    HoldFade(covering || CurrentLean().blend > 0);
    const auto item = InspectCamera();
    const bool looking = item && item->blend > 0;
    const bool atEase = relaxedPull > 0 && !covering && !looking && !wasAiming && !held.id && !FacingForAction() &&
        !Anchored() && CurrentLean().blend <= 0;
    relaxed += ((atEase ? 1.0 : 0.0) - relaxed) * Ease(atEase ? 3.0 : 9.0, step);
    if (relaxed < 0.005) relaxed = 0;
    const auto& forward = view->worldToCam[3];
    const double along = std::hypot(forward[0], forward[1], forward[2]);
    const Cam::At across{x / length, y / length, 0};
    const Cam::At ahead = along > 1e-5 ?
        Cam::At{forward[0] / along, forward[1] / along, forward[2] / along} : Cam::At{-across[1], across[0], 0};
    const RE::NiPoint3 unit{static_cast<float>(ahead[0]), static_cast<float>(ahead[1]), static_cast<float>(ahead[2])};
    RE::NiPoint3 back{};
    if (relaxed > 0) {
        double pull = relaxedPull * relaxed;
        const RE::NiPoint3 to = gamePlace - unit * static_cast<float>(pull + 15);
        if (const auto wall = WallDistance(*player, gamePlace, to)) pull = std::clamp(*wall - 15.0, 0.0, pull);
        back = unit * static_cast<float>(-pull);
        back.z += static_cast<float>(pull * 0.15);
    }
    // Leaning round a corner takes the camera to that shoulder and on past the edge.
    if (const auto lean = CurrentLean(); lean.blend > 0) {
        const double off = std::clamp(std::abs(side), Shoulder::kCentred, Shoulder::kFarthest);
        const double there = lean.side * (off + std::abs(lean.offset));
        shift += (there - (side + shift)) * lean.blend;
    }
    RE::NiPoint3 usual = gamePlace;
    usual.x += static_cast<float>(across[0] * shift) + back.x;
    usual.y += static_cast<float>(across[1] * shift) + back.y;
    usual.z += back.z;
    // How far off them the camera stands when they aim or lean in the open, which is how far it stands in cover.
    static double openReach = kCoverReach;
    if (!covering && !looking && (wasAiming || Anchored())) {
        const auto& at = player->data.location;
        const double reach = (at.x - usual.x) * ahead[0] + (at.y - usual.y) * ahead[1] +
            (at.z + kChestUp - usual.z) * ahead[2];
        if (reach > 60 && reach < 250) openReach += (reach - openReach) * Ease(4.0, step);
    }
    RE::NiPoint3 place = CoverPlace(*player, usual, across, ahead, side + shift,
        std::clamp(openReach, Cam::kNearestBack, Cam::kFarthestBack), covering, step, clock);
    place = LookPlace(*player, place, across, ahead);
    const bool moving = place != gamePlace;
    if (!moving && !placed) return;
    ourPlace = place;
    root->local.translate = ourPlace;
    placed = moving;
    RE::NiUpdateData update;
    root->Update(update);  // carries the move down to the camera that draws
}

void CameraUpdate(RE::ThirdPersonState* state, RE::BSTSmartPointer<RE::TESCameraState>& next) {
    cameraOriginal(state, next);
    Guard([] { ShiftCamera(); });
    Guard([] { ShiftBody(); });
}

using UpdateFn = void (*)(RE::PlayerCharacter*, float);
REL::Relocation<UpdateFn> original;

void PlayerUpdate(RE::PlayerCharacter* player, float delta) {
    // The lock as it stood last frame: while it is on, movement is the game's own.
    if (player) Guard([&] { MovementBefore(*player, delta, lockingThirdPerson || held.id != 0, BlockingMenu()); });
    original(player, delta);
    MovementAfter();
    if (player) Guard([&] {
        MenuStep();
        const bool menu = BlockingMenu();
        CoverStep(*player, delta, menu || Inspecting(), (Scintilla::Live::ReadPadAim().buttons & Mask(binds.lean)) != 0);
        TakeCoverStep(*player, delta, menu || Inspecting(), Mask(binds.swap));
        PoseStep(*player, delta, menu);
        GrabStep(*player, delta, menu);
        SelectStep(*player, delta, menu || Inspecting());
        DamageStep();
        SpotStep(*player, menu);
    });
    if (player) Guard([&] {
        ScopeStep(*player, std::clamp<double>(delta, 0.0, 0.1), BlockingMenu());
        lockingThirdPerson = false;
        TallyStep(std::clamp<double>(delta, 0.0, 0.1));
        areaDrawn = 0;
        Frame(*player, std::clamp<double>(delta, 0.0, 0.1));
        ShowArea();
        Guard([&] { EnemyCardStep(*player, delta, BlockingMenu()); });  // after the lock, so it follows it
        unsigned wanted = 0;
        // A button that starts the lock has to be off before it is pressed: whenever a weapon is out in third person.
        if (enabled && aimingOn && session && options.live && ThirdPerson() && player->GetWeaponMagicDrawn() && !BlockingMenu())
            wanted |= Mask(binds.lock);
        if (held.id && !meleeNow) wanted |= Mask(binds.hold);
        if (held.id && !meleeNow && ScopedGun(*player)) wanted |= Mask(PadButton::LeftStick);  // breath, not sprint
        if (movementOn && lockingThirdPerson) wanted |= Mask(binds.swap);
        if (ScopedAim()) wanted |= Mask(PadButton::Up);
        // The lean button is the lean's alone in third person, which takes VATS off the bumper.
        if (LeanEnabled() && ThirdPerson() && !BlockingMenu()) wanted |= Mask(binds.lean);
        // In cover the swap button turns them round, and crouch is left alone.
        if (InCover()) wanted |= Mask(binds.swap) | Mask(PadButton::RightStick);
        // Each stays off while its button is still down, so letting go does not then open VATS or start a sprint.
        BlockControls(wanted | (blocked & padButtons), (Anchored() && !StickHeldBack()) || InCover());
    });
}
}

bool MarkerShowing() { return markerShown || areaShowing; }
std::uint32_t LockedTarget() { return held.id; }
bool HoldingGun(RE::PlayerCharacter& player) { return ReadGun(player).weapon != nullptr; }
bool AutomaticGun(RE::PlayerCharacter& player) {
    const auto gun = ReadGun(player);
    if (!gun.weapon) return false;
    const auto flags = gun.instance ? gun.instance->flags : gun.weapon->weaponData.flags;
    return (static_cast<std::uint32_t>(flags.underlying()) &
        static_cast<std::uint32_t>(RE::WEAPON_FLAGS::kAutomatic)) != 0;
}


bool CanSee(RE::PlayerCharacter& player, RE::TESObjectREFR& target, const RE::NiPoint3& from, const RE::NiPoint3& to) {
    return Clear(player, &target, {from.x, from.y, from.z}, {to.x, to.y, to.z}, nullptr);
}

std::optional<double> WallDistance(RE::PlayerCharacter& player, const RE::NiPoint3& from, const RE::NiPoint3& to) {
    double at = 0;
    if (Clear(player, nullptr, {from.x, from.y, from.z}, {to.x, to.y, to.z}, nullptr, &at)) return std::nullopt;
    return at;
}

std::optional<double> SurfaceBeside(RE::PlayerCharacter& player, const RE::NiPoint3& from, const RE::NiPoint3& to) {
    auto* cell = player.GetParentCell();
    if (!cell) return std::nullopt;
    const float dx = to.x - from.x, dy = to.y - from.y, dz = to.z - from.z;
    const double length = std::hypot(dx, dy, dz);
    double start = 0.0;
    for (int step = 0; step < kMaxSteps && start < 1.0; ++step) {
        RE::bhkPickData pick;
        const auto along = static_cast<float>(start);
        const RE::NiPoint3 begin{from.x + dx * along, from.y + dy * along, from.z + dz * along};
        pick.SetStartEnd(begin, to);
        pick.castQuery.m_filterData.m_collisionFilterInfo = static_cast<std::uint32_t>(RE::COL_LAYER::kLOS);
        auto* hit = cell->Pick(pick);
        if (!pick.HasHit()) return std::nullopt;
        const double at = start + (1.0 - start) * pick.GetHitFraction();
        auto* ref = hit ? RE::TESObjectREFR::FindReferenceFor3D(hit) : nullptr;
        // The character's own body is stepped through; nobody else is something to lean a hand on.
        if (ref != &player && !(ref && Invisible(*ref))) {
            if (ref && ref->As<RE::Actor>()) return std::nullopt;
            return at * length;
        }
        start = at + kStepVolume / length;
    }
    return std::nullopt;
}

void ConfigureLockOn(const Scintilla::Ini& defaults, const Scintilla::Ini& changes) {
    // Each part's see-through setting, as a percentage, turned into how solid it is drawn.
    const auto solid = [&](const char* key, int seeThrough) {
        for (const auto* ini : {&defaults, &changes})
            if (const auto it = ini->find(key); it != ini->end()) seeThrough = it->second;
        return 1.0 - std::clamp(seeThrough, 0, 100) / 100.0;
    };
    coneOpacity = solid("iLockOnConeSeeThrough", 80);
    orbOpacity = solid("iLockOnOrbSeeThrough", 0);
    ringOpacity = solid("iLockOnRingSeeThrough", 30);
    textOpacity = solid("iLockOnTextSeeThrough", 0);
    areaOpacity = solid("iLockOnAreaSeeThrough", 70);

    const auto choice = [&](const char* key, int fallback) {
        for (const auto* ini : {&defaults, &changes})
            if (const auto it = ini->find(key); it != ini->end()) fallback = it->second;
        return fallback;
    };
    binds = ResolveBinds(choice("iLockOnButton", 0), choice("iLockOnHoldButton", 1), choice("iLockOnSwapButton", 6),
        choice("iLeanButton", 0));
    areaSize = std::clamp(choice("iLockOnArea", 50), 10, 100) / 100.0;
    // Each MCM page has a switch that turns its whole section off.
    aimingOn = choice("bSectionAiming", 1) != 0;
    movementOn = choice("bSectionMovement", 1) != 0;
    const bool coverOn = choice("bSectionCover", 1) != 0, headOn = choice("bSectionHead", 1) != 0;
    const bool selectOn = choice("bSectionSelect", 1) != 0, perksOn = choice("bSectionPerks", 1) != 0;
    perkAccuracy = perksOn && choice("bPerkAccuracy", 1) != 0;
    perkEffects = perksOn && choice("bPerkEffects", 1) != 0;
    if (!movementOn && shoulder.Swapped()) shoulder.Toggle();
    ReadSettings();
    if (enabled && noAutoAim) SetAutoAim(!aimingOn);
    ConfigureMovement(movementOn && choice("bFreeMovement", 1) != 0, choice("iFreeMovementTurnSpeed", 100),
        choice("bCameraFollow", 1) != 0,
        movementOn ? choice("iMovementFeel", 1) : 0);
    relaxedPull = movementOn ? std::clamp(choice("iRelaxedCamera", 40), 0, 100) : 0;
    meleeWanted = choice("bLockOnMelee", 1) != 0;
    leadShots = choice("bLeadShots", 1) != 0;
    showOrb = choice("bAimOrb", 1) != 0;
    showRing = choice("bAimRing", 1) != 0;
    aimPercent = choice("bAimPercent", 1) != 0;
    percentPlace = std::clamp(choice("iAimPercentPlace", 1), 0, 7);
    panelView = std::clamp(choice("iAimPanelView", 2), 0, 3);
    panelZone = std::clamp(choice("iAimPanelZone", 2), 0, 7);
    ConfigurePose(headOn && choice("bLeanIntoTurns", 1) != 0,
        headOn ? std::clamp(choice("iHeadTracking", 1), 0, 2) : 0, headOn && choice("bWallTouch", 1) != 0,
        headOn && choice("bSlopeLean", 1) != 0, headOn && choice("bWallBrace", 1) != 0);
    ConfigureBody(choice("bSectionSpots", 1) != 0 && choice("bSpotBody", 0) != 0);
    ConfigureTakeCover(choice("bSectionTakeCover", 1) != 0, choice("iCoverFacing", 0));
    SelectOptions selecting;
    selecting.enabled = selectOn && choice("bEasySelection", 1) != 0;
    selecting.skipEmpty = choice("bSelectSkipEmpty", 1) != 0;
    selecting.skipClutter = choice("bSelectSkipClutter", 1) != 0;
    selecting.floatName = selectOn && choice("bSelectFloatName", 1) != 0;
    // D-pad left, right, up, down, or none. The lock's own button cannot do both.
    constexpr unsigned kNext[] = {0x0004, 0x0008, 0x0001, 0x0002, 0};
    selecting.next = kNext[std::clamp(choice("iNextItemButton", 0), 0, 4)];
    if (selecting.next == Mask(binds.lock)) selecting.next = 0;
    selecting.circles = selectOn && choice("bSelectCircles", 1) != 0;
    selecting.circleSize = std::clamp(choice("iSelectCircleSize", 100), 50, 300) / 100.0;
    selecting.aim = std::clamp(choice("iSelectAim", 100), 50, 200) / 100.0;
    ConfigureSelect(selecting);
    GrabOptions grabbing;
    grabbing.mode = static_cast<Pickup>(std::clamp(choice("iGrabMode", 2), 0, 2));
    grabbing.needFreeHand = choice("iGrabTwoHanded", 0) == 1;
    grabbing.reach = std::clamp(choice("iGrabReach", 100), 60, 160) / 100.0;
    grabbing.speed = std::clamp(choice("iGrabSpeed", 100), 50, 200) / 100.0;
    grabbing.bend = std::clamp(choice("iGrabBend", 100), 50, 200) / 100.0;
    grabbing.containers = choice("bHandOnContainers", 1) != 0;
    grabbing.inspect = choice("bInspect", 1) != 0;
    grabbing.inspectHint = choice("bInspectHint", 1) != 0;
    ConfigureGrab(grabbing);
    SetSelectReach(grabbing.mode == Pickup::Grab && choice("bGrabNear", 1) != 0 ? Grab::kPickFlat * grabbing.reach : 0.0);
    ConfigureCover(coverOn && choice("bCoverLean", 1) != 0);
    ConfigureScope(movementOn && choice("bScopeThirdPerson", 1) != 0);
    spdlog::info("Lock-on: buttons lock {}, hold {}, swap {}, lean {}", static_cast<int>(binds.lock),
        static_cast<int>(binds.hold), static_cast<int>(binds.swap), static_cast<int>(binds.lean));
}

void InstallLockOn() {
    static bool installed = false;
    if (installed) return;
    installed = true;
    REL::Relocation<std::uintptr_t> vtable{ RE::VTABLE::PlayerCharacter[0] };
    original = vtable.write_vfunc(kUpdateSlot, PlayerUpdate);
    REL::Relocation<std::uintptr_t> camera{ RE::VTABLE::ThirdPersonState[0] };
    cameraOriginal = camera.write_vfunc(0xB, CameraUpdate);  // TESCameraState::Update
    InstallMovement();  // after the shoulder swap, so it runs around it
    InstallPose();
    InstallSelect();
    InstallGrab();
    InstallEffects();
    ReadSettings();
    spdlog::info("Lock-on: ready");
}

void ResetLockOn() {
    Release("load");
    ResetMovement();
    ResetPose();
    ResetCover();
    ResetTakeCover();
    ResetGrab();
    ResetSelect();
    ResetSpots();
    ResetEnemyCard();
    ResetScope();
    ResetEffects();
    ResetSituation();
    breathing = false;
    tapFor = 0;
    remembered.left = 0;
    tally = {};
    lockingThirdPerson = false;
    BlockControls(0, false);
    modifier = false;
    wasAiming = false;
    wasLocking = false;
    notice.Clear();
    settingsRead = false;
}
}
