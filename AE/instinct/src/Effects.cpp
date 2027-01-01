#include "PluginState.h"
#include "Effects.h"

namespace Scintilla::Plugin {
namespace {
using namespace Scintilla::Perks;

constexpr double kShotTravel = 1.0;  // seconds a shot already in the air still counts
constexpr std::uint16_t kGetRandomPercent = 77;

// The condition item of each roll, found in the loaded perk.
std::array<RE::TESConditionItem*, std::size(kRolls)> found{};
double left = 0;

// Highest rank held, from the perk form of each rank in order.
int Rank(RE::PlayerCharacter& player, std::initializer_list<std::uint32_t> forms) {
    int rank = 0, i = 0;
    for (const auto id : forms) {
        ++i;
        if (auto* perk = RE::TESForm::GetFormByID<RE::BGSPerk>(id); perk && player.GetPerkRank(perk) > 0) rank = i;
    }
    return rank;
}

bool Readable(const void* at, std::size_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(at);
    if (address < 0x10000 || (address & 7) != 0) return false;
    MEMORY_BASIC_INFORMATION memory{};
    if (!VirtualQuery(at, &memory, sizeof(memory)) || memory.State != MEM_COMMIT ||
        (memory.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0)
        return false;
    return address + bytes <= reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize;
}

// Along a chain of condition items, the random roll with exactly this number.
RE::TESConditionItem* InChain(void* start, int value) {
    auto* item = static_cast<RE::TESConditionItem*>(start);
    for (int i = 0; i < 16 && Readable(item, sizeof(RE::TESConditionItem)); ++i, item = item->next)
        if (item->data.functionData.function.underlying() == kGetRandomPercent && !item->data.valueIsGlobal &&
            item->data.value == static_cast<float>(value))
            return item;
    return nullptr;
}

// The loader's layout of an entry's conditions is not described anywhere we have, so the entry is searched for them,
// and only an exact match on function and number is ever taken.
RE::TESConditionItem* FindRoll(const Roll& roll) {
    static const REL::Relocation<std::uintptr_t> entryTable{ RE::VTABLE::BGSEntryPointPerkEntry[0] };
    auto* perk = RE::TESForm::GetFormByID<RE::BGSPerk>(roll.perk);
    if (!perk) return nullptr;
    for (auto* entry : perk->perkEntries) {
        auto* bytes = reinterpret_cast<std::uint8_t*>(entry);
        if (!Readable(bytes, 0x40) || *reinterpret_cast<std::uintptr_t*>(bytes) != entryTable.address()) continue;
        if (bytes[0x10] != roll.entry) continue;  // the entry point
        for (std::size_t at = 0x18; at < 0x40; at += 8) {
            void* pointer = *reinterpret_cast<void**>(bytes + at);
            if (auto* item = InChain(pointer, roll.value)) return item;
            if (!Readable(pointer, 4 * sizeof(void*))) continue;
            for (int tab = 0; tab < 4; ++tab)
                if (auto* item = InChain(static_cast<void**>(pointer)[tab], roll.value)) return item;
        }
    }
    return nullptr;
}

void Set(std::size_t i, bool raised) {
    if (found[i]) found[i]->data.value = static_cast<float>(kRolls[i].value + (raised ? FocusBonus() : 0));
}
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
                    case 0x247AB9: w.vatsEnhanced = true; break;
                    case 0x1F04BC: w.stalker = true; break;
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
    int got = 0;
    for (std::size_t i = 0; i < std::size(kRolls); ++i) {
        found[i] = FindRoll(kRolls[i]);
        if (found[i]) ++got;
        else spdlog::warn("Perks: roll not found in perk {:X} (entry {}, {}), left as the game has it", kRolls[i].perk,
            kRolls[i].entry, kRolls[i].value);
    }
    spdlog::info("Perks: {} of {} rolls found", got, std::size(kRolls));
}

std::array<bool, kEffects> ArmEffects(const std::array<int, kEffects>& wanted, const Weapon&, const Ranks& ranks) {
    std::array<bool, kEffects> done{};
    bool any = false;
    for (std::size_t i = 0; i < std::size(kRolls); ++i) {
        const bool raise = Raise(kRolls[i], wanted, ranks);
        Set(i, raise);
        any = any || raise;
        if (raise && found[i]) done[static_cast<int>(kRolls[i].effect)] = true;
    }
    static unsigned reports = 0;
    static bool was = false;
    if (any && !was && reports < 30) {
        ++reports;
        spdlog::info("Perks: aim held, rolls raised by {}", FocusBonus());
    }
    was = any;
    left = any ? kShotTravel : 0;
    return done;
}

void EffectsStep(double dt) {
    if (left > 0 && (left -= dt) <= 0) ResetEffects();
}

void ResetEffects() {
    for (std::size_t i = 0; i < std::size(kRolls); ++i) Set(i, false);
    left = 0;
}
}
