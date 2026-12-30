#include "PluginState.h"
#include "Situation.h"
#include "LockOn.h"
#include "Scope.h"

namespace Scintilla::Plugin {
namespace {
constexpr double kUnitsPerMeter = 70.0;
constexpr double kLookAgain = 0.2;       // seconds between looks with rays
constexpr double kSideReach = 6.0;       // metres each side ray goes
constexpr double kWideOpen = 6.0, kNarrow = 4.0;  // corridor widths, metres, for none and all of the bonus
constexpr double kDogHold = 2.0;         // metres
constexpr double kBreathPerSecond = 12;  // action points, as sprinting; Sniper halves it

double tight = 0, tightSeen = 0, tightWait = 0;
double coverWait = 0;
bool covered = false;
std::uint32_t coverOf = 0;
double breathFor = 0;
bool breathSpent = false;

std::string_view Race(const RE::Actor& actor) {
    return actor.race ? std::string_view(actor.race->formEditorID.c_str()) : std::string_view();
}

bool HasPerk(RE::PlayerCharacter& player, std::uint32_t form) {
    auto* perk = RE::TESForm::GetFormByID<RE::BGSPerk>(form);
    return perk && player.GetPerkRank(perk) > 0;
}

// Dogmeat at the target's throat: the game marks no one as held, so it is taken from where the two of them are.
bool DogHasIt(RE::PlayerCharacter& player, RE::Actor& target, double targetSpeed) {
    if (targetSpeed > 0.6 || !HasPerk(player, 0x4B26D)) return false;  // Attack Dog
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists) return false;
    for (const auto& handle : lists->highActorHandles) {
        const auto dog = handle.get();
        if (!dog || dog->IsDead(false) || Race(*dog) != "DogmeatRace") continue;
        const auto foe = dog->currentCombatTarget.get();
        const auto& a = dog->data.location;
        const auto& b = target.data.location;
        return foe.get() == &target && std::hypot(a.x - b.x, a.y - b.y, a.z - b.z) <= kDogHold * kUnitsPerMeter;
    }
    return false;
}
}

GunFacts ReadGunFacts(const RE::TESObjectWEAP& weapon, const RE::TESObjectWEAP::InstanceData* instance,
    const RE::BGSAimModel::Data* aim, bool scopeKeyword) {
    const RE::TESObjectWEAP::InstanceData& data = instance ? *instance : weapon.weaponData;
    GunFacts out;
    out.scoped = scopeKeyword || Scintilla::Scope::Scoped(data);
    // A scope with no zoom figure counts as the weakest.
    if (out.scoped) out.scope = std::max(2.0f, data.zoomData ? data.zoomData->zoomData.fovMult : 2.0f);
    if (weapon.weaponData.maxRange > 0) out.barrel = data.maxRange / weapon.weaponData.maxRange;
    if (const auto* plain = weapon.weaponData.aimModel; plain && aim) {
        const auto kick = [](const RE::BGSAimModel::Data& d) {
            return d.aimModelRecoilMaxDegPerShot + d.aimModelRecoilMinDegPerShot;
        };
        if (const float before = kick(plain->aimModelData); before > 0) out.recoil = kick(*aim) / before;
    }
    return out;
}

bool ScopedGun(RE::PlayerCharacter& player) {
    auto* process = player.currentProcess;
    auto* middleHigh = process ? process->middleHigh : nullptr;
    if (!middleHigh) return false;
    RE::BSAutoLock lock{middleHigh->equippedItemsLock};
    for (auto& equipped : middleHigh->equippedItems) {
        auto* weapon = equipped.item.object ? equipped.item.object->As<RE::TESObjectWEAP>() : nullptr;
        if (!weapon || equipped.equipIndex.index != 0 || weapon->weaponData.type.get() != RE::WEAPON_TYPE::kGun) continue;
        const auto* instance = static_cast<RE::TESObjectWEAP::InstanceData*>(equipped.item.instanceData.get());
        return Scintilla::Scope::Scoped(instance ? *instance : weapon->weaponData);
    }
    return false;
}

Scintilla::Accuracy::TargetState ReadTargetState(RE::PlayerCharacter& player, RE::Actor& target, double targetSpeed) {
    Scintilla::Accuracy::TargetState out;
    out.down = target.knockState != 0 || target.staggered != 0;
    out.unaware = !target.IsInCombat();
    if (!out.unaware) {
        const auto foe = target.currentCombatTarget.get();
        out.busy = foe && foe.get() != static_cast<RE::Actor*>(&player);
    }
    out.held = DogHasIt(player, target, targetSpeed);
    return out;
}

double CreatureSize(const RE::Actor& target) { return Scintilla::Accuracy::SizeOf(Race(target)); }

double PartOdds(const RE::Actor& target, int part) {
    using Part = RE::BGSBodyPartData::PartType;
    const auto* race = target.race;
    if (part < 0 || !race || !race->bodyPartData) return 1.0;
    const auto chance = [&](int type) {
        const auto* found = race->bodyPartData->partArray[type];
        return found ? static_cast<int>(found->data.toHitChance) : 0;
    };
    const int torso = chance(Part::Torso) ? chance(Part::Torso) : chance(Part::COM);
    return Scintilla::Accuracy::PartShare(chance(part), torso);
}

int CrippledArms(RE::PlayerCharacter& player) {
    auto* values = RE::ActorValue::GetSingleton();
    if (!values) return 0;
    int out = 0;
    for (const auto* arm : {values->leftAttackCondition, values->rightAttackCondition})
        if (arm && player.GetActorValue(*arm) <= 0) ++out;
    return out;
}

bool Mentats(RE::PlayerCharacter& player) { return HasPerk(player, 0x1CC775); }  // the perk Orange Mentats lend

double TightSpace(RE::PlayerCharacter& player, double dt) {
    if ((tightWait -= dt) <= 0) {
        tightWait = kLookAgain;
        const auto& at = player.data.location;
        const RE::NiPoint3 chest{at.x, at.y, at.z + 90.0f};
        const double heading = player.data.angle.z, reach = kSideReach * kUnitsPerMeter;
        double width = 0;
        bool walls = true;
        for (const double side : {-1.0, 1.0}) {
            const RE::NiPoint3 out{static_cast<float>(chest.x + side * std::cos(heading) * reach),
                                   static_cast<float>(chest.y - side * std::sin(heading) * reach), chest.z};
            const auto wall = WallDistance(player, chest, out);
            walls = walls && wall.has_value();
            width += wall.value_or(reach) / kUnitsPerMeter;
        }
        tightSeen = walls ? std::clamp((kWideOpen - width) / (kWideOpen - kNarrow), 0.0, 1.0) : 0.0;
    }
    tight += (tightSeen - tight) * (1.0 - std::exp(-4.0 * std::max(0.0, dt)));
    return tight;
}

bool BehindCover(RE::PlayerCharacter& player, RE::Actor& target, const RE::NiPoint3& torso, double dt) {
    coverWait -= dt;
    if (coverOf == target.GetFormID() && coverWait > 0) return covered;
    coverOf = target.GetFormID();
    coverWait = kLookAgain;
    auto* mine = player.Get3D();
    auto* theirs = target.Get3D();
    if (!mine || !theirs) return covered = false;
    const auto* head = mine->GetObjectByName("HEAD");
    const auto& stand = player.data.location;
    const RE::NiPoint3 from = head ? head->world.translate : RE::NiPoint3{stand.x, stand.y, stand.z + 110.0f};
    // Five places on the body: the chest, above it, low down, and either side of it.
    const auto& bound = theirs->worldBound;
    const float radius = std::clamp(bound.fRadius, 20.0f, 200.0f);
    const double dx = torso.x - from.x, dy = torso.y - from.y, flat = std::max(std::hypot(dx, dy), 1.0);
    const float sx = static_cast<float>(-dy / flat) * radius * 0.2f, sy = static_cast<float>(dx / flat) * radius * 0.2f;
    const float floor = target.data.location.z;
    const RE::NiPoint3 places[] = {
        torso,
        {torso.x, torso.y, bound.center.z + radius * 0.5f},
        {torso.x, torso.y, floor + (torso.z - floor) * 0.45f},
        {torso.x + sx, torso.y + sy, torso.z},
        {torso.x - sx, torso.y - sy, torso.z},
    };
    int hidden = 0;
    for (const auto& place : places)
        if (!CanSee(player, target, from, place)) ++hidden;
    return covered = hidden > 0;
}

bool BreathStep(RE::PlayerCharacter& player, bool able, bool down, bool sniper, double dt) {
    if (!down) {
        breathFor = 0;
        breathSpent = false;
        return false;
    }
    breathFor += dt;
    if (!able || breathSpent || breathFor < kBreathAfter) return false;
    auto* values = RE::ActorValue::GetSingleton();
    if (!values || !values->actionPoints) return false;
    if (player.GetActorValue(*values->actionPoints) <= 0) {
        breathSpent = true;  // out of breath until the button is let go
        return false;
    }
    const double cost = kBreathPerSecond * (sniper ? 0.5 : 1.0) * dt;
    player.ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, *values->actionPoints, static_cast<float>(-cost));
    return true;
}

void ResetSituation() {
    tight = tightSeen = tightWait = coverWait = breathFor = 0;
    covered = breathSpent = false;
    coverOf = 0;
}
}
