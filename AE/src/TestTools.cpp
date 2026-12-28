#include "PluginState.h"
#include "TestTools.h"

namespace Scintilla::Plugin {
namespace {
// One of each kind the reticles and the accuracy rules tell apart. Base game forms.
struct Gift { std::uint32_t id; int count; int rounds; };
constexpr Gift kGifts[]{
    {0x00004822, 1, 100},  // 10mm pistol
    {0x000CE97D, 1, 50},   // .44 pistol
    {0x0015B043, 1, 200},  // submachine gun
    {0x000DF42E, 1, 100},  // combat rifle
    {0x0000463F, 1, 200},  // assault rifle
    {0x0004F46A, 1, 50},   // hunting rifle
    {0x00092217, 1, 50},   // double-barrel shotgun
    {0x0014831C, 1, 100},  // combat shotgun
    {0x0009983B, 1, 200},  // laser gun
    {0x0001F669, 1, 500},  // minigun
    {0x000E5881, 1, 300},  // flamer
    {0x0003F6F8, 1, 10},   // missile launcher
    {0x000BD56F, 1, 5},    // Fat Man
    {0x000913CA, 1, 0},    // combat knife
    {0x000EEBED, 10, 0},   // frag grenade
    {0x000E56C2, 5, 0},    // frag mine
};

bool wantInvisible = false, wantWeapons = false, weaponsWereOn = false, seen = false, giveWeapons = false;

bool detectionOff = false;  // the game's detection switch is not saved, and is back on whenever the game starts

bool Console(RE::PlayerCharacter& player, std::string_view command) {
    auto* factory = RE::IFormFactory::GetFormFactories()[std::to_underlying(RE::ENUM_FORM_ID::kSCPT)];
    auto* script = factory ? static_cast<RE::Script*>(factory->DoCreate()) : nullptr;
    if (!script) return false;
    script->SetText(command);
    RE::ScriptCompiler compiler;
    script->CompileAndRun(&compiler, RE::COMPILER_NAME::kSystemWindow, &player);
    // The script object is left to the game: it is a few bytes, and only made when the switch is flipped.
    return true;
}

// The console's own additem, so each gun arrives with the game's usual parts fitted.
bool AddItem(RE::PlayerCharacter& player, std::uint32_t id, int count) {
    return Console(player, std::format("player.additem {:08X} {}", id, count));
}

void GiveWeapons(RE::PlayerCharacter& player) {
    int given = 0;
    for (const auto& gift : kGifts) {
        auto* weapon = RE::TESForm::GetFormByID<RE::TESObjectWEAP>(gift.id);
        if (!weapon) {
            spdlog::warn("Testing: {:08X} is not a weapon here, skipped", gift.id);
            continue;
        }
        if (!AddItem(player, gift.id, gift.count)) continue;
        if (auto* ammo = weapon->weaponData.ammo; ammo && gift.rounds > 0) AddItem(player, ammo->GetFormID(), gift.rounds);
        spdlog::info("Testing: gave {:08X} {}", gift.id, RE::TESFullName::GetFullName(*weapon));
        ++given;
    }
    spdlog::info("Testing: {} weapons given", given);
}

// "Invisible" means enemies cannot detect you: the console's tdetect. Real invisibility was tried first; it turns the
// Pip-Boy screen see-through and enemies could still find the player. It was saved with the game, so clear it.
void ApplyInvisible(RE::PlayerCharacter& player) {
    if (auto* values = RE::ActorValue::GetSingleton(); values && values->invisibility) {
        const auto& info = *values->invisibility;
        if (player.GetBaseActorValue(info) == 1.0F) {  // 0 in a normal game; Stealth Boys add to it, not to the base
            player.SetBaseActorValue(info, 0.0F);
            spdlog::info("Testing: cleared the old invisibility");
        }
    }
    if (wantInvisible != detectionOff && Console(player, "tdetect")) {
        detectionOff = wantInvisible;
        spdlog::info("Testing: enemy detection {}", detectionOff ? "off" : "on");
    }
}
}

void ConfigureTestTools(const Scintilla::Ini& defaults, const Scintilla::Ini& changes) {
    const auto on = [&](const char* key) {
        if (const auto it = changes.find(key); it != changes.end()) return it->second != 0;
        const auto it = defaults.find(key);
        return it != defaults.end() && it->second != 0;
    };
    wantInvisible = on("bTestInvisible");
    wantWeapons = on("bTestWeapons");
    // Weapons are given when the switch is turned on, not again each time a game is loaded with it left on.
    if (seen && wantWeapons && !weaponsWereOn) giveWeapons = true;
    if (!wantWeapons) giveWeapons = false;
    weaponsWereOn = wantWeapons;
    seen = true;
}

void TestToolsTick() {
    static Clock::time_point next;
    if (!giveWeapons && Clock::now() < next) return;
    next = Clock::now() + std::chrono::seconds(1);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !player->Get3D() || BlockingMenu()) return;
    ApplyInvisible(*player);
    if (giveWeapons) {
        giveWeapons = false;
        GiveWeapons(*player);
    }
}
}
