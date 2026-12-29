#include "PluginState.h"
#include "Effects.h"
#include <random>

namespace Scintilla::Plugin {
namespace {
using namespace Scintilla::Perks;

constexpr double kShotTravel = 1.0;   // seconds a shot already in the air still counts after the aim is let go
constexpr double kOneShot = 0.12;     // pellets and double reports of one shot roll once

struct {
    std::uint32_t target = 0, weapon = 0;
    Part part = Part::Torso;
    std::array<int, kEffects> chances{};
    double left = 0;
} armed;
double sinceRoll = 1.0;
unsigned reports = 0;

// Highest rank held, from the perk form of each rank in order.
int Rank(RE::PlayerCharacter& player, std::initializer_list<std::uint32_t> forms) {
    int rank = 0, i = 0;
    for (const auto id : forms) {
        ++i;
        if (auto* perk = RE::TESForm::GetFormByID<RE::BGSPerk>(id); perk && player.GetPerkRank(perk) > 0) rank = i;
    }
    return rank;
}

// The game's own spell, cast as a script would, so its conditions and effects apply unchanged.
bool Cast(std::uint32_t spellID, RE::PlayerCharacter& player, RE::Actor& target) {
    auto* spell = RE::TESForm::GetFormByID<RE::SpellItem>(spellID);
    const auto game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    if (!spell || !vm) return false;
    const auto handle = vm->GetObjectHandlePolicy().GetHandleForObject(
        RE::BSScript::GetVMTypeID<RE::SpellItem>(), spell);
    RE::BSScript::Variable bound;
    RE::BSScript::PackVariable(bound, spell);  // gives the spell its script object
    return vm->DispatchMethodCall(handle, "Spell", "Cast", nullptr,
        static_cast<RE::TESObjectREFR*>(&player), static_cast<RE::TESObjectREFR*>(&target));
}

bool Cripple(RE::Actor& target, unsigned limb) {
    auto* values = RE::ActorValue::GetSingleton();
    if (!values) return false;
    RE::ActorValueInfo* condition = limb >= 0x1 && limb <= 0x5 ? values->perceptionCondition
        : limb == 0x6 || limb == 0x7 ? values->leftAttackCondition
        : limb == 0x8 || limb == 0x9 ? values->rightAttackCondition
        : limb >= 0xA && limb <= 0xC ? values->leftMobiltyCondition
        : limb >= 0xD && limb <= 0xF ? values->rightMobilityCondition : values->enduranceCondition;
    if (!condition) return false;
    const float left = target.GetActorValue(*condition);
    if (left <= 0) return false;
    target.ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, *condition, -left);
    return true;
}

void Landed(std::uint32_t targetID, std::uint32_t weaponID, unsigned limb) {
    if (armed.left <= 0 || targetID != armed.target || weaponID != armed.weapon) return;
    const bool struck = Struck(armed.part, limb);
    if (reports < 60) {
        ++reports;
        spdlog::info("Perks: focused shot landed on limb {:X}{}", limb, struck ? "" : ", not the part aimed at");
    }
    if (!struck || sinceRoll < kOneShot) return;
    sinceRoll = 0;
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* target = RE::TESForm::GetFormByID<RE::Actor>(targetID);
    if (!player || !target || target->IsDead(false)) return;
    static std::mt19937 roll{std::random_device{}()};
    std::uniform_int_distribution<int> percent(1, 100);
    for (int i = 0; i < kEffects; ++i) {
        if (armed.chances[i] <= 0 || percent(roll) > armed.chances[i]) continue;
        const auto effect = static_cast<Effect>(i);
        const bool done = effect == Effect::Cripple ? Cripple(*target, limb)
            // PerkSniperPush, PerkDisarm, PerkStagger
            : Cast(effect == Effect::Knockdown ? 0x1E325B : effect == Effect::Disarm ? 0x1D604B : 0x1D33D6,
                  *player, *target);
        spdlog::info("Perks: {} on {:08X} ({}%){}", Name(effect), targetID, armed.chances[i], done ? "" : " failed");
    }
}

class HitWatch : public RE::BSTEventSink<RE::TESHitEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent& event, RE::BSTEventSource<RE::TESHitEvent>*) override {
        if (event.usesHitData && event.cause && event.cause->GetFormID() == 0x14 && event.target) {
            const auto target = event.target->GetFormID();
            const auto weapon = event.sourceFormID;
            const auto limb = static_cast<unsigned>(event.hitData.damageLimb.underlying());
            // Acted on from the game's own queue, not from inside the hit.
            if (const auto* tasks = F4SE::GetTaskInterface())
                tasks->AddTask([=] { Guard([=] { Landed(target, weapon, limb); }); });
        }
        return RE::BSEventNotifyControl::kContinue;
    }
} hitWatch;
}

PerkState ReadPerks(RE::PlayerCharacter& player) {
    PerkState out;
    auto* process = player.currentProcess;
    auto* middleHigh = process ? process->middleHigh : nullptr;
    if (!middleHigh) return out;
    {
        RE::BSAutoLock lock{middleHigh->equippedItemsLock};
        for (auto& equipped : middleHigh->equippedItems) {
            auto* weapon = equipped.item.object ? equipped.item.object->As<RE::TESObjectWEAP>() : nullptr;
            if (!weapon || equipped.equipIndex.index != 0) continue;
            out.weaponID = weapon->GetFormID();
            const auto note = [&](RE::BGSKeyword* keyword) {
                auto& w = out.weapon;
                switch (keyword ? keyword->GetFormID() : 0) {
                    case 0x4A0A0: w.pistol = true; break;
                    case 0x4A0A1: w.rifle = true; break;
                    case 0x4A0A2: w.automatic = true; break;
                    case 0x4A0A3: w.heavy = true; break;
                    case 0x226454: w.shotgun = true; break;
                    case 0x9F425: w.hasScope = true; break;
                    case 0x1D604C: w.bigStagger = true; break;
                    default: break;
                }
                return RE::BSContainer::ForEachResult::kContinue;
            };
            weapon->ForEachKeyword(note);
            const auto* data = static_cast<RE::TESObjectWEAP::InstanceData*>(equipped.item.instanceData.get());
            if (data && data->keywords) data->keywords->ForEachKeyword(note);
            break;
        }
    }
    auto& r = out.ranks;
    r.gunslinger = Rank(player, {0x4A09F, 0x4A0A9, 0x4A0AA, 0x6FA1E, 0x65E24});
    r.rifleman = Rank(player, {0x4A0B6, 0x4A0B7, 0x4A0B8, 0x6FA20, 0x65E52});
    r.commando = Rank(player, {0x4A0C5, 0x4A0C6, 0x4A0C7, 0x6FA24, 0x65E0D});
    r.heavy = Rank(player, {0x4A0D6, 0x4A0D7, 0x4A0D8, 0x65E2A, 0x65E2B});
    r.sniper = Rank(player, {0x4C92A, 0x4C92B, 0x4C92C});
    r.concentrated = Rank(player, {0x4D890, 0x1D2459, 0x1D245A});
    r.steadyAim = Rank(player, {0x1D2487, 0x1D2488});
    r.awareness = Rank(player, {0xD2287});
    if (auto* world = RE::TESDataHandler::GetSingleton())
        if (auto* form = world->LookupForm(0x028A22, "DLCNukaWorld.esm"))
            if (auto* perk = form->As<RE::BGSPerk>(); perk && player.GetPerkRank(perk) > 0) r.awareness = 2;
    r.killshot = Rank(player, {0x178D50}) > 0;  // MacCready's gift
    return out;
}

void InstallEffects() {
    static bool installed = false;
    if (installed) return;
    installed = true;
    if (auto* source = RE::TESHitEvent::GetEventSource()) {
        source->RegisterSink(&hitWatch);
        spdlog::info("Perks: watching hits");
    }
}

void ArmEffects(std::uint32_t target, std::uint32_t weapon, Part part, const std::array<int, kEffects>& chances) {
    armed = {target, weapon, part, chances, kShotTravel};
}

void EffectsStep(double dt) {
    armed.left = std::max(0.0, armed.left - dt);
    sinceRoll = std::min(1.0, sinceRoll + dt);
}

void ResetEffects() {
    armed = {};
    reports = 0;
}
}
