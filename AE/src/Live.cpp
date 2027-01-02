#include "Live.h"
#include "Mods.h"
#include "Transfer.h"
#include "UiMailbox.h"
#include "DamageCore.h"
#include "PadSlots.h"
#include <format>
#include <F4SE/F4SE.h>
#include <RE/Fallout.h>
#include <Windows.h>
#include <spdlog/spdlog.h>
#if defined(SCINTILLA_AE)
#include "../ae/AeRuntime.h"
#endif
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <chrono>
#include <map>
#include <mutex>
#include <numbers>
#include <optional>
#include <set>
#include <unordered_map>
#include <functional>
#include <array>
#include <string_view>
#include <vector>

#if defined(SCINTILLA_AE)
// The library only names this event; its one field is the reference under the crosshair.
namespace RE {
class PickRefUpdateEvent {
public:
    ObjectRefHandle pickRef;
};
}
#endif

namespace Scintilla::Live {
namespace {
constexpr const char* kKnownMenus[] = {
    "PipboyMenu", "ContainerMenu", "BarterMenu", "ExamineMenu", "TerminalMenu", "LockpickingMenu",
    "LevelUpMenu", "SleepWaitMenu", "PauseMenu", "Console", "LooksMenu", "BookMenu", "LoadingMenu",
    "MainMenu", "PowerArmorModMenu", "SPECIALMenu", "CreditsMenu", "CookingMenu", "VATSMenu",
    "DialogueMenu", "ScopeMenu", "WorkshopMenu", "FavoritesMenu", "WheelMenu", "ScreenArcherMenu",
    "PhotoMenu", "NAFMenu", "NAFStudioMenu", "FalloutEmotions2Menu", "OCM_outfitChangeMenu",
    "AddItemMenu", "TextInputMenu"};
constexpr std::string_view kPausingMenus[] = {
    "PipboyMenu", "ContainerMenu", "BarterMenu", "ExamineMenu", "TerminalMenu", "LockpickingMenu",
    "LevelUpMenu", "SleepWaitMenu", "PauseMenu", "Console", "LooksMenu", "BookMenu", "LoadingMenu",
    "MainMenu", "PowerArmorModMenu", "SPECIALMenu", "CreditsMenu", "CookingMenu", "NAFMenu",
    "NAFStudioMenu", "FalloutEmotions2Menu", "OCM_outfitChangeMenu", "AddItemMenu", "TextInputMenu"};

std::string Name(const RE::TESForm* form) {
    return form ? ToUtf8(RE::TESFullName::GetFullName(*form)) : std::string{};
}
float Value(RE::Actor& actor, RE::ActorValueInfo* info) { return info ? actor.GetActorValue(*info) : 0.0F; }
float Permanent(RE::Actor& actor, RE::ActorValueInfo* info) { return info ? actor.GetPermanentActorValue(*info) : 0.0F; }
int Round(float value) { return static_cast<int>(std::lround(value)); }
double Round1(double value, double step) { return std::round(value / step) * step; }

RE::WEAPON_TYPE TypeOf(const RE::TESObjectWEAP& weapon) { return weapon.weaponData.type.get(); }
bool IsThrown(const RE::TESObjectWEAP& weapon) {
    const auto type = TypeOf(weapon);
    return type == RE::WEAPON_TYPE::kGrenade || type == RE::WEAPON_TYPE::kMine;
}
bool IsGun(const RE::TESObjectWEAP& weapon) { return TypeOf(weapon) == RE::WEAPON_TYPE::kGun; }

struct Equipped {
    RE::TESObjectWEAP* weapon = nullptr;
    RE::TESObjectWEAP::InstanceData* instance = nullptr;
    RE::TESAmmo* ammo = nullptr;
    int clip = 0;
    int clipMax = 0;
    RE::TESObjectWEAP* thrown = nullptr;
};

Equipped ReadEquipped(RE::Actor& actor) {
    Equipped out;
    auto* process = actor.currentProcess;
    auto* middleHigh = process ? process->middleHigh : nullptr;
    if (!middleHigh) return out;
#if !defined(SCINTILLA_AE)
    if (!Scintilla::EngineLayout::EquippedItemsPlausible(*middleHigh)) return out;
#endif
    RE::BSAutoLock lock{middleHigh->equippedItemsLock};
    for (auto& equipped : middleHigh->equippedItems) {
        auto* weapon = equipped.item.object ? equipped.item.object->As<RE::TESObjectWEAP>() : nullptr;
        if (!weapon) continue;
        if (IsThrown(*weapon)) {
            if (!out.thrown) out.thrown = weapon;
            continue;
        }
        if (equipped.equipIndex.index != 0 || out.weapon) continue;
        out.weapon = weapon;
        out.instance = static_cast<RE::TESObjectWEAP::InstanceData*>(equipped.item.instanceData.get());
        const RE::TESObjectWEAP::InstanceData& data = out.instance ? *out.instance : weapon->weaponData;
#if defined(SCINTILLA_AE)
        auto* state = equipped.data ? RE::fallout_cast<RE::EquippedWeaponData*>(equipped.data.get()) : nullptr;
#else
        auto* state = equipped.data ? Scintilla::EngineLayout::NgSafeCast<RE::EquippedWeaponData*>(equipped.data.get()) : nullptr;
#endif
        out.ammo = state && state->ammo ? state->ammo : data.ammo;
        if (out.ammo && IsGun(*weapon)) {
            out.clipMax = data.ammoCapacity;
            out.clip = state ? static_cast<int>(state->ammoCount) : 0;
        }
    }
    return out;
}

bool HasKeyword(const RE::BGSKeywordForm& form, std::initializer_list<std::string_view> names);

// Which reticle the HUD draws. Mods change a gun's role, so its instance data is read first.
const char* ReticleType(const Equipped& eq) {
    if (!eq.weapon) return eq.thrown ? "thrown" : "melee";
    if (!IsGun(*eq.weapon)) return "melee";
    const RE::TESObjectWEAP::InstanceData& data = eq.instance ? *eq.instance : eq.weapon->weaponData;
    const auto has = [&](std::initializer_list<std::string_view> names) {
        return (data.keywords && HasKeyword(*data.keywords, names)) || HasKeyword(*eq.weapon, names);
    };
    if (has({"WeaponTypeMissileLauncher", "WeaponTypeFatman"})) return "launcher";
    if (has({"WeaponTypeHeavyGun", "WeaponTypeFlamer", "WeaponTypeMinigun"})) return "heavy";
    if (has({"WeaponTypeShotgun"})) return "shotgun";
    if (data.flags.all(RE::WEAPON_FLAGS::kHasScope) || has({"HasScope", "WeaponTypeSniper"})) return "marksman";
    if (data.flags.all(RE::WEAPON_FLAGS::kAutomatic) || has({"WeaponTypeAutomatic"})) return "automatic";
    if (has({"WeaponTypePistol"})) return "pistol";
    return "rifle";
}

struct InventoryRead {
    int ammo = 0;
    int thrown = 0;
    std::string weaponName;
    std::vector<std::string> legendary;
};

InventoryRead ReadInventory(RE::PlayerCharacter& player, const Equipped& eq) {
    InventoryRead out;
    if (!player.inventoryList) return out;
    auto& inventory = *player.inventoryList;
    RE::BSAutoReadLock lock{inventory.rwLock};
    for (auto& item : inventory.data) {
        if (!item.object) continue;
        if (eq.ammo && item.object == eq.ammo) out.ammo += static_cast<int>(item.GetCount());
        if (eq.thrown && item.object == eq.thrown) out.thrown += static_cast<int>(item.GetCount());
        if (eq.weapon && item.object == eq.weapon && out.weaponName.empty()) {
            std::uint32_t id = 0;
            for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++id) {
                if (!stack->IsEquipped()) continue;
                if (const char* name = item.GetDisplayFullName(id); name && *name) out.weaponName = ToUtf8(name);
                out.legendary = Mods::LegendaryEffects(stack->extra.get());
                break;
            }
        }
    }
    return out;
}
}

std::string CleanName(std::string name, bool cutPipes) {
    if (cutPipes) if (const auto bar = name.find(" | "); bar != std::string::npos) name.resize(bar);
    for (;;) {
        const auto start = name.find_first_not_of(" \t");
        if (start == std::string::npos) return {};
        const char open = name[start];
        const char close = open == '[' ? ']' : open == '(' ? ')' : open == '{' ? '}' : 0;
        if (!close) { name.erase(0, start); break; }
        const auto end = name.find(close, start + 1);
        if (end == std::string::npos) { name.erase(0, start); break; }
        const auto rest = name.find_first_not_of(" \t", end + 1);
        if (rest == std::string::npos) { name.erase(0, start); break; }
        name.erase(0, end + 1);
    }
    if (const auto brace = name.find("{{{"); brace != std::string::npos && brace > 0 && name.find("}}}", brace) != std::string::npos)
        name.resize(brace);
    while (!name.empty() && (name.back() == ' ' || name.back() == '\t')) name.pop_back();
    return name;
}

std::string Untranslate(std::string text) {
    if (text.size() < 2 || text[0] != '$') return text;
    text.erase(0, 1);
    bool start = true;
    for (auto& c : text) {
        if (c == '_') c = ' ';
        if (c == ' ') { start = true; continue; }
        c = static_cast<char>(start ? std::toupper(static_cast<unsigned char>(c)) : std::tolower(static_cast<unsigned char>(c)));
        start = false;
    }
    return text;
}

std::string ToUtf8(std::string_view text) {
    if (text.empty()) return {};
    const int length = static_cast<int>(text.size());
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), length, nullptr, 0) > 0) return std::string(text);
    const int wide = MultiByteToWideChar(1252, 0, text.data(), length, nullptr, 0);
    std::wstring buffer(static_cast<std::size_t>(wide), L'\0');
    MultiByteToWideChar(1252, 0, text.data(), length, buffer.data(), wide);
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, buffer.data(), wide, nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<std::size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, buffer.data(), wide, result.data(), bytes, nullptr, nullptr);
    return result;
}

double Heading() {
#if defined(SCINTILLA_AE)
    AE_GATE("bCompass", 0.0);
#endif
    auto* player = RE::PlayerCharacter::GetSingleton();
    double heading = player ? player->data.angle.z * 180.0 / std::numbers::pi : 0.0;
    auto* pc = RE::PlayerCamera::GetSingleton();
    const bool third = pc && pc->currentState && pc->currentState->id.get() == RE::CameraStates::k3rdPerson;
    auto* camera = RE::Main::WorldRootCamera();
    if (camera) {
        const auto& m = camera->worldToCam;
        const double fx = m[3][0], fy = m[3][1];
        if (fx * fx + fy * fy > 1e-6) {
            double cam = std::fmod(std::atan2(fx, fy) * 180.0 / std::numbers::pi, 360.0);
            if (cam < 0) cam += 360.0;
            double own = std::fmod(heading, 360.0);
            if (own < 0) own += 360.0;
            static int loggedFirst = 0, loggedThird = 0;
            int& n = third ? loggedThird : loggedFirst;
            if (n < 3) {
                spdlog::info("Compass ({}): camera {:.0f}, character {:.0f}", third ? "third person" : "first person", cam, own);
                ++n;
            }
            if (third) heading = cam;
        }
    }
    heading = std::fmod(heading, 360.0);
    return heading < 0 ? heading + 360.0 : heading;
}

Json ReadFast(Raw& raw) {
    Json out = Json::object();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) { raw.valid = false; return out; }
    raw.valid = true;
    out["heading"] = Round1(Heading(), 0.5);
    const auto eq = ReadEquipped(*player);
    out["clip"] = eq.clip;
    return out;
}

Json ReadVitals(Raw& raw) {
    Json out = Json::object();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* av = RE::ActorValue::GetSingleton();
    if (!player || !av) return out;

    const int hp = Round(Value(*player, av->health));
    out["hp"] = hp;
    out["hpMax"] = std::max(hp, Round(Permanent(*player, av->health)));
    const int ap = Round(Value(*player, av->actionPoints));
    out["ap"] = ap;
    out["apMax"] = std::max(ap, Round(Permanent(*player, av->actionPoints)));
    raw.radsValue = Value(*player, av->rads);
    raw.radsPermanent = Permanent(*player, av->rads);
    out["rads"] = std::clamp(Round(raw.radsValue), 0, 1000);
    return out;
}

bool IsAds() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return false;
    const auto gun = static_cast<RE::GUN_STATE>(player->gunState);
    return gun == RE::GUN_STATE::kSighted || gun == RE::GUN_STATE::kFireSighted;
}


bool IsSneaking() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    return player && player->IsSneaking();
}

Json ReadContext(Raw& raw) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return nullptr;
    Json menus = Json::array();
    raw.menuOpen = false;
    if (auto* ui = RE::UI::GetSingleton()) {
        for (const auto* name : kKnownMenus) {
            if (!ui->GetMenuOpen(RE::BSFixedString(name))) continue;
            menus.push_back(name);
            for (auto pausing : kPausingMenus) if (pausing == name) raw.menuOpen = true;
        }
    }
    raw.powerArmor = RE::PowerArmor::PlayerInPowerArmor();
    const bool ads = IsAds();
    bool photo = false;
    for (const auto& m : menus) if (m == "PhotoMenu" || m == "ScreenArcherMenu") photo = true;
#if defined(SCINTILLA_AE)
    const bool thirdPerson = AE::options.ReadIf("bCrosshair", [] {
        auto* camera = RE::PlayerCamera::GetSingleton();
        return camera && camera->currentState && camera->currentState->id.get() == RE::CameraStates::k3rdPerson;
    }, false);
#else
    auto* camera = RE::PlayerCamera::GetSingleton();
    const bool thirdPerson = camera && camera->currentState && camera->currentState->id.get() == RE::CameraStates::k3rdPerson;
#endif
    return Json{{"menus", menus}, {"powerArmor", raw.powerArmor},
                {"ads", ads}, {"thirdPerson", thirdPerson},
                {"scene", Mods::PlayerInScene()}, {"photo", photo}, {"hudHidden", LatestNativeHud().hidden}};
}

Json ReadSlow(Raw& raw) {
    Json out = Json::object();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* av = RE::ActorValue::GetSingleton();
    if (!player || !av) { raw.valid = false; return out; }
    raw.valid = true;

    const auto limb = [&](RE::ActorValueInfo* info) {
        const float max = std::max(1.0F, Permanent(*player, info));
        return std::clamp(Value(*player, info) / max, 0.0F, 1.0F);
    };
    const LimbFractions fractions{limb(av->perceptionCondition), limb(av->enduranceCondition), limb(av->leftAttackCondition),
                                  limb(av->rightAttackCondition), limb(av->leftMobiltyCondition), limb(av->rightMobilityCondition)};
    out["limbs"] = Json{{"head", Round1(fractions.head, 0.01)}, {"torso", Round1(fractions.torso, 0.01)},
                        {"larm", Round1(fractions.larm, 0.01)}, {"rarm", Round1(fractions.rarm, 0.01)},
                        {"lleg", Round1(fractions.lleg, 0.01)}, {"rleg", Round1(fractions.rleg, 0.01)}};
    out["limbStatus"] = ReadLimbStatus(fractions);

    raw.level = player->GetLevel();
    raw.experience = Value(*player, av->experience);
    raw.perks = std::max<int>(0, player->perkCount);
    out["level"] = raw.level;
    out["xp"] = Round1(Scintilla::XpFraction(raw.level, raw.experience), 0.001);
    out["perkPoints"] = raw.perks;

    std::string location, region;
    auto* place = player->GetCurrentLocation();
    location = Name(place);
    auto* cell = player->GetParentCell();
    if (location.empty() && cell) location = Name(cell);
    if (cell && cell->IsExterior() && cell->worldSpace) region = Name(cell->worldSpace);
    if (region.empty() && place) {
        auto* root = place;
        while (root->parentLoc && root->parentLoc != root) root = root->parentLoc;
        if (root != place) region = Name(root);
    }
    static std::string lastRegion;
    if (region.empty()) region = lastRegion; else lastRegion = region;
    out["location"] = location;
    out["region"] = region;
    out["combat"] = player->IsInCombat();

    const auto eq = ReadEquipped(*player);
    const auto inv = ReadInventory(*player, eq);
    out["weapon"] = CleanName(!inv.weaponName.empty() ? inv.weaponName : Name(eq.weapon), true);
    out["weaponLegendary"] = inv.legendary;
    out["weaponType"] = ReticleType(eq);
    out["clip"] = eq.clip;
    out["clipMax"] = eq.clipMax;
    out["reserve"] = eq.clipMax > 0 ? std::max(0, inv.ammo - eq.clip) : 0;
    raw.ammoInInventory = eq.ammo ? inv.ammo : -1;
    if (eq.thrown && inv.thrown > 0) out["explosive"] = Json{{"name", CleanName(Name(eq.thrown), true)}, {"count", inv.thrown}};
    else out["explosive"] = nullptr;

    if (auto* calendar = RE::Calendar::GetSingleton()) {
        if (calendar->gameHour) raw.hour = calendar->gameHour->value;
        if (calendar->timeScale) raw.timescale = calendar->timeScale->value;
    }

    out["context"] = ReadContext(raw);
    return out;
}

namespace {
bool HasKeyword(const RE::BGSKeywordForm& form, std::initializer_list<std::string_view> names) {
    bool found = false;
    form.ForEachKeyword([&](RE::BGSKeyword* keyword) {
        const std::string_view id = keyword ? keyword->GetFormEditorID() : "";
        for (auto name : names) if (id == name) { found = true; return RE::BSContainer::ForEachResult::kStop; }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return found;
}
bool Contains(std::string_view text, std::string_view part) {
    if (part.size() > text.size()) return false;
    for (std::size_t i = 0; i + part.size() <= text.size(); ++i) {
        bool same = true;
        for (std::size_t j = 0; j < part.size() && same; ++j)
            same = std::tolower(static_cast<unsigned char>(text[i + j])) == std::tolower(static_cast<unsigned char>(part[j]));
        if (same) return true;
    }
    return false;
}
std::pair<const char*, const char*> Classify(const RE::AlchemyItem& item, std::string_view name) {
    constexpr std::uint32_t kFood = 0x2, kMedicine = 0x10000;
    const auto flags = item.data.flags;
    const bool addictive = item.data.addictionItem != nullptr;
    const bool drink = HasKeyword(item, {"ObjectTypeDrink", "ObjectTypeNukaCola", "ObjectTypeAlcohol", "ObjectTypeWater"}) ||
                       Contains(name, "nuka") || Contains(name, "water") || Contains(name, "sarsaparilla") ||
                       Contains(name, "beer") || Contains(name, "whiskey") || Contains(name, "vodka") ||
                       Contains(name, "bourbon") || Contains(name, "wine") || Contains(name, "rum");
    if (Contains(name, "radaway")) return {"med", "ivbag"};
    if (Contains(name, "stimpak")) return {"med", "syringe"};
    if (Contains(name, "psycho")) return {"chem", "bolt"};
    if (Contains(name, "med-x")) return {"chem", "shield"};
    if (Contains(name, "jet")) return {"chem", "hourglass"};
    if (Contains(name, "buff")) return {"chem", "dumbbell"};
    if (drink) return {"drink", "bottle"};
    if ((flags & kFood) || HasKeyword(item, {"ObjectTypeFood"})) return {"food", "food"};
    if (addictive || HasKeyword(item, {"ObjectTypeChem"})) return {"chem", "capsule"};
    if (flags & kMedicine) return {"med", "capsule"};
    return {"med", "capsule"};
}
}

Json ReadEffects(std::string& key, float maxSeconds) {
#if defined(SCINTILLA_AE)
    AE_GATE("bEffects", Json::array());
#endif
    Json out = Json::array();
    key.clear();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* list = player ? player->GetActiveEffectList() : nullptr;
    if (!list) return out;
    struct Group { const RE::AlchemyItem* item; float duration; float remaining; };
    std::vector<Group> groups;
    using Flag = RE::ActiveEffect::Flags;
    for (auto& entry : list->data) {
        auto* effect = entry.get();
        if (!effect || !effect->spell) continue;
        if (effect->flags.any(Flag::kInactive, Flag::kDispelled, Flag::kWornOff)) continue;
        auto* item = effect->spell->As<RE::AlchemyItem>();
        if (!item || effect->duration <= 0) continue;
        if (maxSeconds > 0 && effect->duration > maxSeconds) continue;
        const float remaining = effect->duration - effect->elapsedSeconds;
        if (remaining <= 0) continue;
        auto it = std::find_if(groups.begin(), groups.end(), [&](const Group& g) { return g.item == item; });
        if (it == groups.end()) groups.push_back({item, effect->duration, remaining});
        else { it->duration = std::max(it->duration, effect->duration); it->remaining = std::max(it->remaining, remaining); }
    }
    std::sort(groups.begin(), groups.end(), [](const Group& a, const Group& b) { return a.remaining < b.remaining; });
    if (groups.size() > 10) groups.resize(10);
    for (const auto& g : groups) {
        char id[16];
        std::snprintf(id, sizeof(id), "%08x", g.item->GetFormID());
        const auto full = Name(g.item);
        const auto [kind, icon] = Classify(*g.item, full);
        const auto name = CleanName(full, false);
        out.push_back(Json{{"id", id}, {"name", name}, {"kind", kind}, {"icon", icon},
                           {"duration", Round1(g.duration, 1)}, {"remaining", Round1(g.remaining, 0.1)}});
        key += id;
        key += ',';
    }
    return out;
}

namespace {
const char* MarkerType(int type) {
    switch (type) {
    case 0: case 6: case 14: return "cave";
    case 15: return "vault";
    case 12: case 13: case 66: case 67: case 68: return "settlement";
    case 1: case 2: case 9: case 10: case 11: case 17: case 22: case 25: case 29: case 43: case 49:
    case 51: case 54: case 55: case 56: case 58: return "city";
    case 4: case 7: case 16: case 32: case 33: case 36: case 40: case 52: return "factory";
    case 3: case 5: case 8: case 18: case 19: case 20: case 21: case 23: case 24: case 26: case 27: case 28:
    case 30: case 31: case 34: case 35: case 37: case 38: case 39: case 41: case 42: case 44: case 45: case 46:
    case 47: case 48: case 50: case 53: case 57: case 59: case 60: case 61: case 62: case 63: case 64: case 65:
        return "landmark";
    default: return nullptr;
    }
}
}

namespace {
double HeightThreshold() {
#if defined(SCINTILLA_AE)
    AE_GATE("bMarkerHeights", 250.0);
#endif
    if (auto* gmst = RE::GameSettingCollection::GetSingleton()) {
        auto* setting = gmst->GetSetting("fQuestMarkerZDiffThreshold:Interface");
        if (!setting) setting = gmst->GetSetting("fQuestMarkerZDiffThreshold");
        if (setting && setting->GetType() == RE::Setting::SETTING_TYPE::kFloat && setting->GetFloat() > 0) return setting->GetFloat();
    }
    return 250.0;
}
void AddHeight(Json& marker, double dzUnits, double threshold) {
    if (std::abs(dzUnits) <= threshold) return;
    const long meters = std::lround(dzUnits / 70.0);
    marker["dz"] = meters != 0 ? meters : (dzUnits > 0 ? 1 : -1);
}
std::map<std::uint32_t, std::optional<double>> mapMarkerZ;
std::optional<double> MapMarkerZ(std::uint32_t formId) {
#if defined(SCINTILLA_AE)
    AE_GATE("bMarkerHeights", std::nullopt);
#endif
    if (!formId) return std::nullopt;
    auto it = mapMarkerZ.find(formId);
    if (it != mapMarkerZ.end()) return it->second;
    std::optional<double> z;
    if (auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(formId)) z = ref->data.location.z;
    mapMarkerZ.emplace(formId, z);
    return z;
}
}

namespace {
struct MarkerZ { double x = 0, y = 0; std::optional<double> z; std::chrono::steady_clock::time_point tried{}; };
std::map<std::uint32_t, MarkerZ> markerZ;
std::chrono::steady_clock::time_point lastZScan{};
std::uint32_t markerSpace = 0;

void ResolveMarkerHeights(const std::vector<std::pair<std::uint32_t, std::pair<double, double>>>& want) {
#if defined(SCINTILLA_AE)
    AE_GATE("bMarkerHeights", );
#endif
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* cell = player ? player->GetParentCell() : nullptr;
    if (!cell || want.empty()) return;
    std::vector<RE::TESObjectCELL*> cells{cell};
    if (cell->IsExterior()) {
        if (auto* data = RE::TESDataHandler::GetSingleton()) {
            for (auto* other : data->GetFormArray<RE::TESObjectCELL>()) {
                if (other && other != cell && other->IsExterior() && other->worldSpace == cell->worldSpace &&
                    #if defined(SCINTILLA_AE)
                    other->cellState == RE::TESObjectCELL::CELL_STATE::kAttached
#else
                    other->cellState.get() == RE::TESObjectCELL::CELL_STATE::kAttached
#endif
                    )
                    cells.push_back(other);
            }
        }
    }
    std::vector<double> best(want.size(), 1e9);
    std::vector<std::optional<double>> found(want.size());
    for (auto* c : cells) {
        RE::BSAutoLock guard{c->spinLock};
        for (auto& ref : c->references) {
            if (!ref) continue;
            const auto& p = ref->data.location;
            for (std::size_t i = 0; i < want.size(); ++i) {
                const double d = std::abs(p.x - want[i].second.first) + std::abs(p.y - want[i].second.second);
                if (d <= 4.0 && d < best[i]) { best[i] = d; found[i] = p.z; }
            }
        }
    }
    const auto now = std::chrono::steady_clock::now();
    int hits = 0;
    for (std::size_t i = 0; i < want.size(); ++i) {
        auto& e = markerZ[want[i].first];
        e.x = want[i].second.first; e.y = want[i].second.second; e.z = found[i]; e.tried = now;
        if (found[i]) ++hits;
    }
    static int logged = 0;
    if (logged < 5) { spdlog::info("Quest marker heights: {} of {} found in {} loaded cells", hits, want.size(), cells.size()); ++logged; }
}
}

void ResetCompass() {
    markerZ.clear();
    mapMarkerZ.clear();
    lastZScan = {};
    markerSpace = 0;
}

Json ReadQuests(const Pipboy::Snapshot& pip, double locationRangeMeters) {
#if defined(SCINTILLA_AE)
    AE_GATE("bCompass", (Json{{"markers", Json::array()}, {"tracker", nullptr}}));
#endif
    Json out{{"markers", Json::array()}, {"tracker", nullptr}};
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !pip.connected) return out;
    auto* cell = player->GetParentCell();
    const bool interior = cell && cell->IsInterior();
    const auto space = cell ? (interior || !cell->worldSpace ? cell->GetFormID() : cell->worldSpace->GetFormID()) : 0;
    if (space != markerSpace) {
        ResetCompass();
        markerSpace = space;
    }
#if defined(SCINTILLA_AE)
    const double px = player->data.location.x, py = player->data.location.y;
    const double pz = AE::Enabled("bMarkerHeights") ? player->data.location.z : 0.0;
#else
    const double px = player->data.location.x, py = player->data.location.y, pz = player->data.location.z;
#endif
    const double zThreshold = HeightThreshold();

    if (auto pin = CustomWaypointMarker(interior ? pip.customLocal : pip.customWorld, px, py); !pin.is_null())
        out["markers"].push_back(std::move(pin));
    const auto challenges = Mods::ChallengeQuestId();
    std::vector<std::uint32_t> active;
    for (const auto& q : pip.quests) if (q.active) active.push_back(q.formId);
    const auto isActive = [&](const Pipboy::QuestMarker& m) {
        for (auto id : m.quests) if (std::find(active.begin(), active.end(), id) != active.end()) return true;
        return false;
    };

    double nearestTracked = -1;
    const Pipboy::Quest* tracked = nullptr;
    for (const auto& q : pip.quests) if (q.active && q.formId != 0 && q.formId != challenges) { tracked = &q; break; }
    std::vector<std::pair<std::uint32_t, std::pair<double, double>>> heightWanted;
    std::vector<MarkerSpot> spots;
    for (const auto& m : pip.markers) spots.push_back({m.x, m.y, m.onDoor});
    const auto leaders = MergeDoorMarkers(spots);
    std::vector<std::size_t> groupSize(pip.markers.size(), 0);
    std::vector<char> groupActive(pip.markers.size(), 0);
    for (std::size_t i = 0; i < pip.markers.size(); ++i) {
        ++groupSize[leaders[i]];
        if (isActive(pip.markers[i])) groupActive[leaders[i]] = 1;
    }
    for (std::size_t i = 0; i < pip.markers.size(); ++i) {
        const auto& m = pip.markers[i];
        const double dx = m.x - px, dy = m.y - py;
        const double dist = std::sqrt(dx * dx + dy * dy) / 70.0;
        if (interior && dist > 400) continue;
        if (dist > 40000) continue;
        if (tracked && std::find(m.quests.begin(), m.quests.end(), tracked->formId) != m.quests.end())
            if (nearestTracked < 0 || dist < nearestTracked) nearestTracked = dist;
        if (leaders[i] != i) continue;
        double b = std::atan2(dx, dy) * 180.0 / std::numbers::pi;
        if (b < 0) b += 360;
        char id[24];
        std::snprintf(id, sizeof(id), "pq%u", m.pipId);
        Json marker{{"id", id}, {"t", m.onDoor ? "door" : "quest"}, {"b", Round1(b, 0.5)},
                    {"dist", std::lround(dist)}, {"label", DoorGroupLabel(m.name, groupSize[i])},
                    {"active", groupActive[i] != 0}};
        if ((m.pipId & 0x80000000u) && m.hasZ) {
#if defined(SCINTILLA_AE)
            if (AE::Enabled("bMarkerHeights"))
#endif
            if (dist < 300) AddHeight(marker, m.z - pz, zThreshold);
        } else if (dist < 300) {
            auto it = markerZ.find(m.pipId);
            const bool moved = it != markerZ.end() && (std::abs(it->second.x - m.x) > 4 || std::abs(it->second.y - m.y) > 4);
            const bool stale = it == markerZ.end() || moved ||
                               std::chrono::steady_clock::now() - it->second.tried > std::chrono::seconds(10);
            if (stale) heightWanted.push_back({m.pipId, {m.x, m.y}});
            if (it != markerZ.end() && !moved && it->second.z) AddHeight(marker, *it->second.z - pz, zThreshold);
        }
        out["markers"].push_back(std::move(marker));
    }
    if (!heightWanted.empty() && std::chrono::steady_clock::now() - lastZScan > std::chrono::seconds(2)) {
        lastZScan = std::chrono::steady_clock::now();
        if (heightWanted.size() > 24) heightWanted.resize(24);
        ResolveMarkerHeights(heightWanted);
    }

    if (!interior && locationRangeMeters > 0) {
        for (const auto& l : pip.locations) {
            if (!l.visible || l.name.empty()) continue;
            const double dx = l.x - px, dy = l.y - py;
            const double dist = std::sqrt(dx * dx + dy * dy) / 70.0;
            if (dist > locationRangeMeters) continue;
            double b = std::atan2(dx, dy) * 180.0 / std::numbers::pi;
            if (b < 0) b += 360;
            static std::map<int, bool> typesLogged;
            if (l.type >= 0 && typesLogged.size() < 80 && typesLogged.emplace(l.type, true).second)
                spdlog::info("Map marker type {}: {}", l.type, l.name);
            const char* t = MarkerType(l.type);
            if (l.workshop) t = "settlement";
            else if (t) {}
            else if (Contains(l.name, "vault")) t = "vault";
            else if (Contains(l.name, "cave") || Contains(l.name, "cavern") || Contains(l.name, "grotto") || Contains(l.name, "tunnel")) t = "cave";
            else if (Contains(l.name, "factory") || Contains(l.name, "plant") || Contains(l.name, "works") || Contains(l.name, "mill") ||
                     Contains(l.name, "industr") || Contains(l.name, "yard") || Contains(l.name, "refinery")) t = "factory";
            else if (Contains(l.name, "diamond city") || Contains(l.name, "goodneighbor") || Contains(l.name, "bunker hill") ||
                     Contains(l.name, "covenant") || Contains(l.name, "city")) t = "city";
            else t = "landmark";
            char id[24];
            std::snprintf(id, sizeof(id), "pl%u", l.pipId);
            Json marker{{"id", id}, {"t", t}, {"b", Round1(b, 0.5)}, {"dist", std::lround(dist)},
                        {"label", l.name}, {"disc", l.discovered}};
            if (const auto z = MapMarkerZ(l.markerFormId)) AddHeight(marker, *z - pz, zThreshold);
            out["markers"].push_back(std::move(marker));
        }
    }

    if (tracked) {
        Json objectives = Json::array();
        bool first = true;
        for (const auto& o : tracked->objectives) {
            Json item{{"t", CleanName(o.text, false)}, {"done", o.completed}};
            if (first && !o.completed && nearestTracked >= 0) { item["dist"] = std::lround(nearestTracked); first = false; }
            objectives.push_back(std::move(item));
        }
        Json others = Json::array();
        for (const auto& q : pip.quests)
            if (q.active && &q != tracked && q.formId != challenges && !q.text.empty()) others.push_back(CleanName(q.text, false));
        out["tracker"] = Json{{"title", CleanName(tracked->text, false)}, {"objectives", objectives}, {"others", others}};
    }
    return out;
}

namespace {
// What the game's quick-loot list leaves out: each item's icon group, effect, weight and value.
struct LootStack { RE::TESBoundObject* object; std::string name; std::uint32_t count; RE::BSTSmartPointer<RE::ExtraDataList> extra; bool used = false; };

std::string LowerCase(std::string text) {
    for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

void LootDetail(Json& out, RE::TESBoundObject* object, const std::string& name) {
    float weight = -1.0F;
    int value = -1;
    const char* group = "other";
    const char* icon = "misc";
    if (auto* weapon = object->As<RE::TESObjectWEAP>()) {
        const auto& data = weapon->weaponData;
        weight = data.weight;
        value = static_cast<int>(data.value);
        switch (TypeOf(*weapon)) {
        case RE::WEAPON_TYPE::kGrenade: group = "grenade"; icon = "grenade"; break;
        case RE::WEAPON_TYPE::kMine: group = "mine"; icon = "mine"; break;
        case RE::WEAPON_TYPE::kGun:
            if (HasKeyword(*weapon, {"WeaponTypePistol"})) { group = "pistol"; icon = "pistol"; }
            else if (HasKeyword(*weapon, {"WeaponTypeShotgun"})) { group = "shotgun"; icon = "shotgun"; }
            else if (HasKeyword(*weapon, {"WeaponTypeHeavyGun", "WeaponTypeFlamer", "WeaponTypeMissileLauncher", "WeaponTypeMinigun"})) { group = "heavy"; icon = "heavy"; }
            else { group = "rifle"; icon = "rifle"; }
            break;
        default: group = "melee"; icon = "knife"; break;
        }
        if (data.attackDamage > 0) out["dmg"] = static_cast<int>(data.attackDamage);
    } else if (auto* armor = object->As<RE::TESObjectARMO>()) {
        weight = armor->armorData.weight;
        value = static_cast<int>(armor->armorData.value);
        group = "apparel";
        icon = "apparel";
        if (armor->armorData.rating > 100) out["arm"] = static_cast<int>(armor->armorData.rating / 100);
    } else if (auto* aid = object->As<RE::AlchemyItem>()) {
        weight = aid->GetFormWeight();
        value = aid->data.costOverride;
        const auto kind = Classify(*aid, name);
        const std::string_view shape = kind.second;
        group = "aid";
        icon = shape == "syringe" ? "stimpak" : shape == "ivbag" ? "radaway" : shape == "bottle" ? "nuka" : shape == "food" ? "food" : "chem";
        for (const auto* effect : aid->listOfEffects) {
            if (!effect || !effect->effectSetting) continue;
            const auto* av = effect->effectSetting->data.primaryAV;
            const char* edid = av ? av->GetFormEditorID() : nullptr;
            float magnitude = effect->data.magnitude;
            if (!edid || !*edid || magnitude <= 0.0F) continue;
            const auto id = LowerCase(edid);
            const bool harmful = effect->effectSetting->data.flags.any(RE::EffectSetting::EffectSettingData::Flag::kDetrimental);
            if (id == "health" && !out.contains("hp")) out["hp"] = std::lround(harmful ? -magnitude : magnitude);
            else if (id == "rads" && !out.contains("rad"))
                out["rad"] = std::lround(harmful ? magnitude : -magnitude);
        }
    } else if (auto* ammo = object->As<RE::TESAmmo>()) {
        weight = ammo->GetFormWeight();
        value = ammo->GetFormValue();
        group = "ammo";
        icon = "ammo";
    } else if (auto* misc = object->As<RE::TESObjectMISC>()) {
        weight = misc->GetFormWeight();
        value = misc->GetFormValue();
    } else if (auto* book = object->As<RE::TESObjectBOOK>()) {
        weight = book->GetFormWeight();
        value = book->GetFormValue();
    }
    out["g"] = group;
    out["ic"] = icon;
    if (weight >= 0.0F) out["w"] = std::round(weight * 10.0F) / 10.0F;
    if (value >= 0) out["v"] = value;
}
namespace { Json FavouriteMods(const RE::ExtraDataList* extra); }  // defined with the favourites wheel, one level down

// What the loot list says about a row beyond its figures: a gun's fitted mods and ammunition, what junk breaks down
// into, how many are already carried, and whether a magazine or holotape has been read.
void LootMore(Json& out, RE::TESBoundObject* object, const RE::ExtraDataList* extra, RE::FavoritesManager& favorites,
    const std::unordered_map<const RE::TESForm*, std::uint32_t>& carried) {
    const auto have = [&](const RE::TESForm* form) -> std::uint32_t {
        const auto it = carried.find(form);
        return it == carried.end() ? 0U : it->second;
    };
    if (auto* weapon = object->As<RE::TESObjectWEAP>()) {
        Json mods = Json::array();
        for (const auto& mod : FavouriteMods(extra)) {
            const auto name = mod[1].get<std::string>();
            // The parts a gun comes with say nothing about it.
            if (name.starts_with("Standard") || name.starts_with("No ") || mods.size() >= 4) continue;
            mods.push_back(name);
        }
        if (!mods.empty()) out["mods"] = std::move(mods);
        const auto* data = extra ? extra->GetByType<RE::ExtraInstanceData>() : nullptr;
        const auto* instance = data ? static_cast<const RE::TESObjectWEAP::InstanceData*>(data->data.get()) : nullptr;
        const RE::TESAmmo* ammo = instance ? instance->ammo : weapon->weaponData.ammo;
        const auto type = TypeOf(*weapon);
        if (ammo && type != RE::WEAPON_TYPE::kGrenade && type != RE::WEAPON_TYPE::kMine) {
            const auto name = CleanName(Name(ammo), true);
            if (!name.empty()) { out["ammo"] = name; out["have"] = have(ammo); }
        }
    } else if (object->As<RE::AlchemyItem>() || object->As<RE::TESAmmo>()) {
        out["have"] = have(object);
    } else if (auto* misc = object->As<RE::TESObjectMISC>()) {
        if (!misc->componentData) return;
        Json parts = Json::array();
        for (const auto& [form, amount] : *misc->componentData) {
            if (!form || parts.size() >= 6) continue;
            const auto name = CleanName(Name(form), true);
            if (name.empty()) continue;
            Json part{{"n", name}, {"q", std::max<std::uint32_t>(1, amount.i)}};
            const auto* component = form->As<RE::BGSComponent>();
            // Tagged for search, as set at a workbench.
            if (component && favorites.favoritedComponents.find(component) != favorites.favoritedComponents.end())
                part["tag"] = true;
            parts.push_back(std::move(part));
        }
        if (!parts.empty()) out["parts"] = std::move(parts);
    } else if (auto* book = object->As<RE::TESObjectBOOK>()) {
        // A magazine teaches a perk. The game keeps "read" as a bit beside that.
        bool magazine = (book->data.flags & 0x10) != 0;
        book->ForEachKeyword([&](RE::BGSKeyword* keyword) {
            if (keyword && std::string_view(keyword->formEditorID.c_str()).find("PerkMag") != std::string_view::npos)
                magazine = true;
            return magazine ? RE::BSContainer::ForEachResult::kStop : RE::BSContainer::ForEachResult::kContinue;
        });
        if (magazine && !(book->data.flags & 0x08)) out["unread"] = true;
        static std::set<const RE::TESForm*> told;
        if (told.size() < 12 && told.insert(book).second)
            spdlog::info("Loot: book '{}' flags {:02x}, magazine {}", Name(book),
                static_cast<unsigned>(static_cast<std::uint8_t>(book->data.flags)), magazine);
    } else if (auto* note = object->As<RE::BGSNote>()) {
        if (!note->hasBeenRead) out["unread"] = true;
    }
}
}

// The game's prompt gives only a name, so find that item among the references around the player:
// the one with that name, within reach, closest to the way the player faces.
Json ReadAimed(const std::string& name) {
#if defined(SCINTILLA_AE)
    AE_GATE("bQuickLoot", nullptr);
#endif
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* cell = player ? player->parentCell : nullptr;
    if (!cell || name.empty()) return nullptr;
    const std::string want = LowerCase(name);
    const auto& at = player->data.location;
    const float heading = player->data.angle.z;
    RE::TESBoundObject* best = nullptr;
    double bestScore = 1e9;
    {
        RE::BSAutoLock guard{cell->spinLock};
        for (auto& ref : cell->references) {
            if (!ref) continue;
            const double dx = ref->data.location.x - at.x, dy = ref->data.location.y - at.y;
            const double distance = std::sqrt(dx * dx + dy * dy);
            if (distance > 350.0) continue;
            auto* base = ref->GetObjectReference();
            if (!base || !(base->As<RE::TESObjectWEAP>() || base->As<RE::TESObjectARMO>() || base->As<RE::AlchemyItem>() ||
                           base->As<RE::TESAmmo>() || base->As<RE::TESObjectMISC>() || base->As<RE::TESObjectBOOK>()))
                continue;
            const char* display = ref->GetDisplayFullName();
            if (!display || LowerCase(CleanName(ToUtf8(display), false)) != want) continue;
            const double off = std::abs(std::remainder(std::atan2(dx, dy) - heading, 6.283185307179586));
            const double score = distance + off * 200.0;
            if (score < bestScore) { bestScore = score; best = base; }
        }
    }
    if (!best) return nullptr;
    Json out = Json::object();
    LootDetail(out, best, name);
    return out;
}

Json ReadLoot(const std::function<std::string(const char*)>& keyFor, std::string* log) {
#if defined(SCINTILLA_AE)
    AE_GATE("bQuickLoot", nullptr);
#endif
    auto* player = RE::PlayerCharacter::GetSingleton();
#if defined(SCINTILLA_AE)
    auto* favorites = RE::FavoritesManager::GetSingleton();
#else
    static REL::Relocation<RE::FavoritesManager**> singleton{ REL::RelocationID(198281, 2694399) };
    auto* favorites = *singleton;
#endif
#if defined(SCINTILLA_AE)
    if (!player || !favorites) aeReadScope.Fail();
#endif
    if (!player || !favorites) return nullptr;
    auto& sink = favorites->quickContainerMode;
    RE::BSAutoLock lock{sink.dataLock};
    const auto& stored = sink.eventDataStruct.optionalValue;
    if (!stored.has_value()) return nullptr;
    const auto& d = stored.value();
    const auto container = d.containerRef.get();
    if (!container) return nullptr;
    const double dx = container->data.location.x - player->data.location.x;
    const double dy = container->data.location.y - player->data.location.y;
    if (std::sqrt(dx * dx + dy * dy) > 450) return nullptr;
    double facing = std::atan2(dx, dy) - player->data.angle.z;
    facing = std::remainder(facing, 2 * std::numbers::pi);
    if (std::abs(facing) > 1.3) return nullptr;

    // The game's list carries names and counts only, so each row is matched to the container's own stack for its details.
    std::vector<LootStack> stacks;
    if (container->inventoryList) {
        auto& list = *container->inventoryList;
        RE::BSAutoReadLock inventoryLock{list.rwLock};
        for (auto& entry : list.data) {
            if (!entry.object) continue;
            std::uint32_t id = 0;
            for (auto* stack = entry.stackData.get(); stack; stack = stack->nextStack.get(), ++id) {
                const char* text = entry.GetDisplayFullName(id);
                stacks.push_back({entry.object, text && *text ? ToUtf8(text) : Name(entry.object), stack->GetCount(), stack->extra});
            }
        }
    }
    std::unordered_map<const RE::TESForm*, std::uint32_t> carried;
    if (player->inventoryList) {
        auto& own = *player->inventoryList;
        RE::BSAutoReadLock ownLock{own.rwLock};
        for (const auto& entry : own.data)
            if (entry.object) carried[entry.object] += entry.GetCount();
    }
    Json items = Json::array();
    for (std::uint32_t i = 0; i < d.itemData.size(); ++i) {
        const auto& it = d.itemData[i];
        const auto raw = ToUtf8(it.itemName.c_str());
        const auto count = std::max<std::uint32_t>(1, it.itemCount);
        Json item{{"n", CleanName(raw, false)}, {"q", count}};
        if (it.isLegendary) item["leg"] = true;
        if (it.isFavorite) item["fav"] = true;
        if (it.isBetterThanEquippedItem) item["better"] = true;
        LootStack* match = nullptr;
        for (auto& s : stacks) {
            if (s.used || s.name != raw) continue;
            if (s.count == count) { match = &s; break; }
            if (!match) match = &s;
        }
        if (match) {
            match->used = true;
            LootDetail(item, match->object, raw);
            LootMore(item, match->object, match->extra.get(), *favorites, carried);
        }
        items.push_back(std::move(item));
    }
    Json keys = Json::array();
    const auto addKey = [&](const char* event, std::string text) {
        if (text.empty()) return;
        Json k{{"text", Untranslate(CleanName(ToUtf8(text), false))}};
        if (auto key = keyFor(event); !key.empty()) k["key"] = key;
        keys.push_back(std::move(k));
    };
    if (d.buttonAEnabled) addKey("Activate", d.aButtonText.c_str());
    if (d.buttonXEnabled) addKey("ReadyWeapon", "Transfer");
    if (d.perkButtonEnabled) addKey("Jump", d.perkButtonText.c_str());
    using Mode = RE::QuickContainerMode;
    const auto mode = d.mode.get();
    Json out{{"name", CleanName(ToUtf8(d.containerName.c_str()), false)}, {"items", items},
             {"sel", std::max(0, d.selectedClipIndex)}, {"keys", keys}};
    if (d.isLocked) out["locked"] = true;
    if (mode == Mode::kStealing || mode == Mode::kStealingPowerArmor) out["steal"] = true;
    if (log) {
        char line[160];
        std::snprintf(line, sizeof(line), "%08x items %u sel %d mode %d locked %d", container->GetFormID(),
                      d.itemData.size(), d.selectedClipIndex, static_cast<int>(mode), d.isLocked ? 1 : 0);
        *log = line;
    }
    return out;
}

namespace {
std::string SettingValue(RE::Setting& setting) {
    using T = RE::Setting::SETTING_TYPE;
    switch (setting.GetType()) {
    case T::kBinary: return setting.GetBinary() ? "true" : "false";
    case T::kInt: return std::to_string(setting.GetInt());
    case T::kUInt: return std::to_string(setting.GetUInt());
    case T::kFloat: { char b[32]; std::snprintf(b, sizeof(b), "%.2f", setting.GetFloat()); return b; }
    case T::kString: return "\"" + std::string(setting.GetString()) + "\"";
    default: return "?";
    }
}
bool SettingWanted(std::string_view key) {
    std::string k(key);
    for (auto& c : k) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const char* part : {"compass", "hostile", "enemy", "marker"})
        if (k.find(part) != std::string::npos) return true;
    return false;
}
}

void LogCompassSettings() {
#if defined(SCINTILLA_AE)
    AE_GATE("bCompass", );
#endif
    static bool done = false;
    if (done) return;
    done = true;
    int count = 0;
    std::string line;
    const auto add = [&](const char* source, RE::Setting* setting) {
        if (!setting || count >= 120) return;
        const auto key = setting->GetKey();
        if (key.empty() || !SettingWanted(key)) return;
        line += std::string(source) + " " + std::string(key) + "=" + SettingValue(*setting) + "; ";
        ++count;
    };
    if (auto* game = RE::GameSettingCollection::GetSingleton())
        for (auto& entry : game->settings) add("GMST", entry.second);
    if (auto* ini = RE::INISettingCollection::GetSingleton())
        for (auto* setting : ini->settings) add("INI", setting);
    if (auto* pref = RE::INIPrefSettingCollection::GetSingleton())
        for (auto* setting : pref->settings) add("Prefs", setting);
    spdlog::info("Compass-related settings ({}): {}", count, line);
}

Json ReadEnemies() {
#if defined(SCINTILLA_AE)
    AE_GATE("bEnemies", Json::array());
#endif
    Json out = Json::array();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* lists = RE::ProcessLists::GetSingleton();
#if defined(SCINTILLA_AE)
    if (!player || !lists) aeReadScope.Fail();
#endif
    if (!player || !lists) return out;
    const double px = player->data.location.x, py = player->data.location.y;
    double base = 1576.0, mult = 256.0;
    if (auto* gmst = RE::GameSettingCollection::GetSingleton()) {
        auto* b = gmst->GetSetting("fPerceptionCompassBase");
        auto* m = gmst->GetSetting("fPerceptionCompassMult");
        if (b && b->GetType() == RE::Setting::SETTING_TYPE::kFloat && m && m->GetType() == RE::Setting::SETTING_TYPE::kFloat) {
            base = b->GetFloat();
            mult = m->GetFloat();
        }
    }
    auto* av = RE::ActorValue::GetSingleton();
    const double perception = av ? std::max(0.0F, Value(*player, av->perception)) : 1.0;
    const double zThreshold = HeightThreshold();
    const double kEnemyMeters = std::clamp((base + mult * perception) / 70.0, 10.0, 200.0);
    static double loggedRange = -1;
    if (std::abs(kEnemyMeters - loggedRange) >= 1.0) {
        spdlog::info("Enemy compass range {:.0f} m (base {:.0f} + {:.0f} x Perception {:.0f})", kEnemyMeters, base, mult, perception);
        loggedRange = kEnemyMeters;
    }
    std::vector<RE::BSPointerHandle<RE::Actor>> handles(lists->highActorHandles.begin(), lists->highActorHandles.end());
    handles.insert(handles.end(), lists->middleHighActorHandles.begin(), lists->middleHighActorHandles.end());
    for (const auto& handle : handles) {
        const auto actor = handle.get();
        if (!actor || actor.get() == player || actor->IsDisabled() || actor->IsDead(false) || !actor->IsInCombat()) continue;
        const double dx = actor->data.location.x - px, dy = actor->data.location.y - py;
        const double dist = std::sqrt(dx * dx + dy * dy) / 70.0;
        if (dist > kEnemyMeters) continue;
        const auto target = actor->currentCombatTarget.get();
        if (!target) continue;
        if (target.get() != player && !Mods::IsCompanion(*target)) continue;
        double b = std::atan2(dx, dy) * 180.0 / std::numbers::pi;
        if (b < 0) b += 360;
        char id[16];
        std::snprintf(id, sizeof(id), "e%08x", actor->GetFormID());
        Json marker{{"id", id}, {"t", "enemy"}, {"b", Round1(b, 1)}, {"dist", std::lround(dist)}};
#if defined(SCINTILLA_AE)
        if (AE::Enabled("bMarkerHeights"))
#endif
        AddHeight(marker, actor->data.location.z - player->data.location.z, zThreshold);
        out.push_back(std::move(marker));
    }
    return out;
}

namespace {
constexpr std::string_view kInfectKeyword = "infect";

template <class Visit>
void ForEachActiveEffect(Visit&& visit) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* list = player ? player->GetActiveEffectList() : nullptr;
    if (!list) return;
    using Flag = RE::ActiveEffect::Flags;
    for (auto& entry : list->data) {
        auto* effect = entry.get();
        if (!effect || !effect->spell || effect->flags.any(Flag::kInactive, Flag::kDispelled, Flag::kWornOff)) continue;
        if (!effect->spell->As<RE::SpellItem>() && !effect->spell->As<RE::AlchemyItem>() && !effect->spell->As<RE::EnchantmentItem>()) continue;
        auto* setting = effect->effect ? effect->effect->effectSetting : nullptr;
        visit(*effect, Name(effect->spell), setting ? Name(setting) : std::string{});
    }
}
}

// What has newly landed on the player, told apart by the effect's English name. Food and chems are left out.
Json ReadStruck() {
#if defined(SCINTILLA_AE)
    AE_GATE("bEffects", Json::array());
#endif
    constexpr std::pair<std::string_view, const char*> kLooks[] = {
        {"burn", "fire"}, {"incendiary", "fire"}, {"cryo", "frost"}, {"freez", "frost"}, {"shock", "shock"},
        {"electri", "shock"}, {"poison", "poison"}, {"bleed", "bleed"}, {"radiation", "radiation"}, {"plasma", "plasma"}};
    static std::vector<const RE::ActiveEffect*> seen;
    std::vector<const RE::ActiveEffect*> now;
    Json out = Json::array();
    ForEachActiveEffect([&](const RE::ActiveEffect& effect, const std::string& name, const std::string& baseName) {
        if (effect.spell->As<RE::AlchemyItem>()) return;
        std::string text = name + " " + baseName;
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (text.find("resist") != std::string::npos) return;
        const bool drain = text.find("drain") != std::string::npos;
        const char* look = drain ? "drainsp" : nullptr;
        for (const auto& [word, fx] : kLooks)
            if (!look && text.find(word) != std::string::npos) look = fx;
        if (!look) return;
        now.push_back(&effect);
        if (std::find(seen.begin(), seen.end(), &effect) == seen.end())
            out.push_back(Json{{"bar", drain ? "ap" : "hp"}, {"fx", look}});
    });
    seen = std::move(now);
    return out;
}

std::map<std::string, float> ReadIllnesses(float timescale) {
#if defined(SCINTILLA_AE)
    AE_GATE("bSurvival", {});
#endif
    std::map<std::string, float> out;
    constexpr std::pair<std::string_view, const char*> kNames[] = {
        {kInfectKeyword, "infection"}, {"parasit", "parasites"}, {"insomni", "insomnia"},
        {"letharg", "lethargy"}, {"weak", "weakness"}, {"fatigue", "fatigue"}};
    ForEachActiveEffect([&](const RE::ActiveEffect& effect, const std::string& name, const std::string&) {
        if (!effect.spell->As<RE::SpellItem>()) return;
        for (const auto& [part, id] : kNames) {
            if (!Contains(name, part)) continue;
            const float left = effect.duration > 0 ? std::max(0.0F, effect.duration - effect.elapsedSeconds) * timescale / 3600.0F : -1.0F;
            auto it = out.find(id);
            if (it == out.end() || left > it->second) out[id] = left;
            break;
        }
    });
    return out;
}

namespace {
std::uint32_t ReadArmorSlots() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* process = player ? player->currentProcess : nullptr;
    auto* middleHigh = process ? process->middleHigh : nullptr;
    std::uint32_t slots = 0;
#if !defined(SCINTILLA_AE)
    if (middleHigh && !Scintilla::EngineLayout::EquippedItemsPlausible(*middleHigh)) middleHigh = nullptr;
#endif
    if (!middleHigh) return slots;
    RE::BSAutoLock lock{middleHigh->equippedItemsLock};
    for (auto& equipped : middleHigh->equippedItems) {
        auto* armor = equipped.item.object ? equipped.item.object->As<RE::TESObjectARMO>() : nullptr;
#if defined(SCINTILLA_AE)
        if (armor) slots |= armor->bipedModelData.bipedObjectSlots;
#else
        if (armor) slots |= armor->RE::BGSBipedObjectForm::GetFilledSlots();
#endif
    }
    return slots;
}
}

Json ReadLimbStatus(const LimbFractions& limbs) {
    bool infectionVisible = true;
#if defined(SCINTILLA_AE)
    infectionVisible = AE::Enabled("bSurvival");
#endif
    bool infected = false;
    std::vector<std::string> names;
    ForEachActiveEffect([&](const RE::ActiveEffect&, const std::string& name, const std::string& baseName) {
        for (const auto* text : {&name, &baseName}) {
            const auto match = MatchLimbEffect(*text);
            if (infectionVisible && match.infection) infected = true;
            if (match.bleed) names.push_back(*text);
        }
    });
    return MakeLimbStatus(limbs, infected, names, ReadArmorSlots());
}

Json ReadParty(Json* allyMarkers) {
#if defined(SCINTILLA_AE)
    AE_GATE("bCompanions", Json::array());
#endif
    Json out = Json::array();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* lists = RE::ProcessLists::GetSingleton();
    auto* av = RE::ActorValue::GetSingleton();
#if defined(SCINTILLA_AE)
    if (!player || !lists || !av) aeReadScope.Fail();
#endif
    if (!player || !lists || !av) return out;
    using Bool = RE::Actor::BOOL_FLAGS;
    for (const auto& handle : lists->highActorHandles) {
        const auto actor = handle.get();
        if (!actor || actor.get() == player || actor->IsDead(false)) continue;
        if (!Mods::IsCompanion(*actor)) continue;
        const char* display = actor->GetDisplayFullName();
        const auto name = CleanName(display && *display ? ToUtf8(display) : Name(actor->GetObjectReference()), false);
        if (name.empty()) continue;
        const float max = std::max(1.0F, Permanent(*actor, av->health));
        const float hp = std::clamp(Value(*actor, av->health) / max, 0.0F, 1.0F);
        const auto life = static_cast<RE::LIFE_STATE>(actor->lifeState);
        const bool downed = life == RE::LIFE_STATE::kBleedout || life == RE::LIFE_STATE::kEssentialDown ||
                            life == RE::LIFE_STATE::kUnconscious;
        Json member{{"name", name}, {"hp", Round1(downed ? 0 : hp, 0.02)}, {"state", downed ? "downed" : "following"}};
        if (allyMarkers) {
            const double dx = actor->data.location.x - player->data.location.x;
            const double dy = actor->data.location.y - player->data.location.y;
            double b = std::atan2(dx, dy) * 180.0 / std::numbers::pi;
            if (b < 0) b += 360;
            Json marker{{"id", "ally:" + name}, {"t", "ally"}, {"b", Round1(b, 1)},
                        {"dist", std::lround(std::sqrt(dx * dx + dy * dy) / 70.0)}, {"label", name}};
#if defined(SCINTILLA_AE)
            if (AE::Enabled("bMarkerHeights"))
#endif
            AddHeight(marker, actor->data.location.z - player->data.location.z, HeightThreshold());
            allyMarkers->push_back(std::move(marker));
        }
        if (Contains(name, "dogmeat")) member["type"] = "dog";
        if (const auto affinity = Mods::Affinity(*actor)) member["affinity"] = std::clamp(std::round(*affinity), -1000.0F, 1000.0F);
        Mods::LogFollowerState(*actor, name);
        out.push_back(std::move(member));
    }
    std::sort(out.begin(), out.end(), [](const Json& a, const Json& b) { return a["name"] < b["name"]; });
    return out;
}

namespace {
int NeedSlot(const char* need) { return need[0] == 'f' ? 0 : need[0] == 'w' ? 1 : 2; }
std::atomic<int> messageStages[3] = {-1, -1, -1};
}

bool NoteSurvivalMessage(const std::string& text) {
    const auto stage = ParseSurvivalMessage(text);
    if (!stage) return false;
    messageStages[NeedSlot(stage->need)] = stage->stage;
    spdlog::info("Survival message '{}' -> {} stage {}", text, stage->need, stage->stage);
    return true;
}
void ClearSurvivalMessage(const char* need) { if (need) messageStages[NeedSlot(need)] = -1; }
std::array<int, 3> SurvivalMessageStages() { return {messageStages[0].load(), messageStages[1].load(), messageStages[2].load()}; }
void SetSurvivalMessageStages(const std::array<int, 3>& stages) {
    for (int i = 0; i < 3; ++i) messageStages[i] = stages[i] >= -1 && stages[i] <= 5 ? stages[i] : -1;
}

Json ReadSurvival() {
#if defined(SCINTILLA_AE)
    AE_GATE("bSurvival", (Json{{"survival", Json{{"on", false}}}}));
#endif
    auto* player = RE::PlayerCharacter::GetSingleton();
#if defined(SCINTILLA_AE)
    if (!player) aeReadScope.Fail();
#endif
    if (!player) return Json::object();
    const auto difficulty = static_cast<int>(player->GetDifficultyLevel());
    const bool on = difficulty >= static_cast<int>(RE::DIFFICULTY_LEVEL::kSurvival);
    Json out{{"survival", Json{{"on", on}}}};
    if (!on) return out;
    if (auto* av = RE::ActorValue::GetSingleton(); av && av->fatigue) {
        const float apMax = std::max(1.0F, Permanent(*player, av->actionPoints));
        out["survival"]["fatigue"] = std::clamp(Value(*player, av->fatigue) / apMax, 0.0F, 0.9F);
    }
    if (auto adrenaline = Mods::ReadAdrenaline(); !adrenaline.is_null()) out["survival"]["adrenaline"] = std::move(adrenaline);
    int stages[3] = {0, 0, 0};
    bool found[3] = {false, false, false};
    std::string seen;
    if (auto* list = player->GetActiveEffectList()) {
        using Flag = RE::ActiveEffect::Flags;
        for (auto& entry : list->data) {
            auto* effect = entry.get();
            if (!effect || !effect->spell || effect->flags.any(Flag::kInactive, Flag::kDispelled, Flag::kWornOff)) continue;
            if (effect->spell->As<RE::AlchemyItem>()) continue;
            const auto spell = Name(effect->spell);
            auto* setting = effect->effect ? effect->effect->effectSetting : nullptr;
            const auto mgef = setting ? Name(setting) : std::string{};
            std::string desc;
            if (setting && setting->magicItemDescription.c_str()) desc = ToUtf8(setting->magicItemDescription.c_str());
            if (desc.starts_with("<ID=")) desc.clear();
            if (seen.size() < 2500) {
                seen += spell;
                if (!mgef.empty() && mgef != spell) { seen += " / "; seen += mgef; }
                if (spell.empty() && mgef.empty()) {
                    char ids[96];
                    std::snprintf(ids, sizeof(ids), "[spell %08X mgef %08X av %s]", effect->spell->GetFormID(), setting ? setting->GetFormID() : 0,
                                  setting && setting->data.primaryAV ? setting->data.primaryAV->formEditorID.c_str() : "-");
                    seen += ids;
                    if (!desc.empty()) { seen += " '"; seen += desc.substr(0, 80); seen += "'"; }
                }
                seen += "; ";
            }
            const auto shortDesc = desc.substr(0, 40);
            for (const auto* name : {&spell, &mgef, &shortDesc}) {
                if (name->empty() || name->size() > 48) continue;
                for (const auto& s : kNeedStages) {
                    if (!Contains(*name, s.name)) continue;
                    const int slot = NeedSlot(s.need);
                    stages[slot] = std::max(stages[slot], s.stage);
                    found[slot] = true;
                    break;
                }
            }
        }
    }
    static bool avsLogged = false;
    if (!avsLogged) {
        avsLogged = true;
        if (auto* data = RE::TESDataHandler::GetSingleton()) {
            int shown = 0;
            for (auto* info : data->GetFormArray<RE::ActorValueInfo>()) {
                if (!info || shown >= 40) continue;
                const std::string edid = info->formEditorID.c_str() ? info->formEditorID.c_str() : "";
                if (!Contains(edid, "hunger") && !Contains(edid, "thirst") && !Contains(edid, "sleep") && !Contains(edid, "fatigue") &&
                    !Contains(edid, "hc_") && !Contains(edid, "food") && !Contains(edid, "water"))
                    continue;
                spdlog::info("Survival actor value {} ({:08X}) = {:.2f} / base {:.2f}", edid, info->GetFormID(), Value(*player, info),
                             Permanent(*player, info));
                ++shown;
            }
        }
    }
    static std::string seenLogged;
    if (seen != seenLogged) { spdlog::info("Survival effects on player: {}", seen.empty() ? "(none)" : seen); seenLogged = seen; }
    for (int i = 0; i < 3; ++i) if (const int m = messageStages[i]; !found[i] && m >= 0) stages[i] = m;
    out["survival"]["stages"] = Json{{"food", stages[0]}, {"water", stages[1]}, {"rest", stages[2]}};
    out["needs"] = Json{{"food", Round1(1.0 - stages[0] / 5.0, 0.01)}, {"water", Round1(1.0 - stages[1] / 5.0, 0.01)},
                        {"rest", Round1(1.0 - stages[2] / 5.0, 0.01)}};
    return out;
}

Json ReadWeight(RE::Actor* who) {
    auto* player = who ? who : static_cast<RE::Actor*>(RE::PlayerCharacter::GetSingleton());
    auto* av = RE::ActorValue::GetSingleton();
    if (!player || !av) return nullptr;
#if defined(SCINTILLA_AE)
    return Json{{"cur", std::lround(player->GetWeightInContainer())}, {"max", std::lround(Value(*player, av->carryWeight))}};
#else
    using func_t = float (*)(RE::TESObjectREFR*);
    static REL::Relocation<func_t> func{ REL::RelocationID(1377567, 2201001) };
    return Json{{"cur", std::lround(func(player))}, {"max", std::lround(Value(*player, av->carryWeight))}};
#endif
}

namespace {
Json TargetJson(RE::Actor& actor, RE::ActorValue& av) {
    const char* display = actor.GetDisplayFullName();
    const auto name = CleanName(display && *display ? ToUtf8(display) : Name(actor.GetObjectReference()), false);
    const float max = std::max(1.0F, Permanent(actor, av.health));
    const float pct = actor.IsDead(false) ? 0.0F : std::clamp(Value(actor, av.health) / max, 0.0F, 1.0F);
    Json t{{"name", name}, {"level", static_cast<int>(actor.GetLevel())}, {"pct", Round1(pct, 0.01)}};
    if (Contains(name, "legendary")) t["legendary"] = true;
    if (auto mutations = Mods::Mutations(actor); !mutations.empty()) t["mutations"] = std::move(mutations);
    return t;
}
}

Json ReadTarget(std::uint32_t lastHitId, bool recentHit) {
#if defined(SCINTILLA_AE)
    AE_GATE("bTarget", nullptr);
#endif
    auto* player = RE::PlayerCharacter::GetSingleton();
#if defined(SCINTILLA_AE)
    if (!player) aeReadScope.Fail();
#endif
    auto* av = RE::ActorValue::GetSingleton();
    if (!player || !av) return nullptr;
    RE::NiPointer<RE::Actor> aimed;
    {
        RE::BSAutoLock lock{player->autoAimActor.dataLock};
        if (player->autoAimActor.optionalValue.has_value()) aimed = player->autoAimActor.optionalValue.value().get();
    }
    using Bool = RE::Actor::BOOL_FLAGS;
    if (aimed && aimed.get() != player && !aimed->IsDead(false) && !Mods::IsCompanion(*aimed)) {
        const double dx = aimed->data.location.x - player->data.location.x, dy = aimed->data.location.y - player->data.location.y;
        double facing = std::remainder(std::atan2(dx, dy) - player->data.angle.z, 2 * std::numbers::pi);
        const bool inFront = std::abs(facing) < 0.6 && std::sqrt(dx * dx + dy * dy) < 120 * 70;
        const bool relevant = aimed->GetHostileToActor(player) || aimed->IsInCombat() || (recentHit && aimed->GetFormID() == lastHitId);
        if (inFront && relevant) return TargetJson(*aimed, *av);
    }
    if (recentHit && lastHitId) {
        if (auto* hit = RE::TESForm::GetFormByID<RE::Actor>(lastHitId)) return TargetJson(*hit, *av);
    }
    return nullptr;
}

Json ReadStealth(int* raw) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!player || !lists) return Json{{"sneaking", false}, {"mult", nullptr}};
    if (!player->IsSneaking()) return Json{{"sneaking", false}, {"mult", nullptr}};
    std::uint32_t los = 0;
    const int level = lists->RequestHighestDetectionLevelAgainstActor(player, los);
    if (raw) *raw = level;
    return Json{{"sneaking", true}, {"level", std::clamp(level, 0, 100)}, {"mult", nullptr}};
}

namespace {
using GValue = RE::Scaleform::GFx::Value;
thread_local RE::Scaleform::GFx::Movie* activeHudMovie = nullptr;
UiMailbox<NativeHudRequest, NativeHudSnapshot> nativeHud;
std::atomic<bool> nativeHudLoading{true};
RE::Scaleform::GFx::Movie* HudMovie() {
    return activeHudMovie;
}
bool Var(RE::Scaleform::GFx::Movie* movie, const char* path, GValue& out) {
#if defined(SCINTILLA_AE)
    const bool ok = movie && movie->GetVariable(&out, path) && out.IsObject();
    AE::Observe(path, ok);
    if (ok) AE::SelfCheckOnce(path);
    return ok;
#else
    return movie && movie->GetVariable(&out, path) && out.IsObject();
#endif
}
std::string Member(const GValue& v, const char* name) {
    GValue m;
    if (v.IsObject() && v.GetMember(name, &m) && m.IsString() && m.GetString()) return ToUtf8(m.GetString());
    return {};
}
double Number(const GValue& v, const char* name, double fallback) {
    GValue m;
    if (!v.IsObject() || !v.GetMember(name, &m)) return fallback;
    if (m.IsNumber()) return m.GetNumber();
    if (m.IsInt()) return m.GetInt();
    if (m.IsUInt()) return m.GetUInt();
    return fallback;
}
bool Shown(const GValue& clip) {
    GValue vis;
    const bool visible = !(clip.GetMember("visible", &vis) && vis.IsBoolean()) || vis.GetBoolean();
    return visible && Number(clip, "alpha", 1.0) > 0.05;
}
std::string Trim(std::string s) {
    for (auto& c : s) if (c == '\r' || c == '\n' || c == '\t') c = ' ';
    const auto a = s.find_first_not_of(' ');
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(' ') - a + 1);
}
void Texts(GValue obj, std::vector<std::string>& out, int depth) {
    if (!obj.IsObject() || depth > 6 || !Shown(obj)) return;
    if (auto text = Trim(Member(obj, "text")); !text.empty()) out.push_back(text);
    const int n = static_cast<int>(Number(obj, "numChildren", 0));
    for (int i = 0; i < n && i < 32; ++i) {
        GValue child;
        if (obj.Invoke("getChildAt", &child, std::array<GValue, 1>{GValue(i)})) Texts(child, out, depth + 1);
    }
}
constexpr const char* kSubtitles = "root.BottomCenterGroup_mc.SubtitleText_mc";
constexpr const char* kTutorial = "root.HUDNotificationsGroup_mc.TutorialText_mc";
constexpr const char* kMessages = "root.HUDNotificationsGroup_mc.Messages_mc";
constexpr const char* kRollover = "root.CenterGroup_mc.RolloverWidget_mc";
// The game's button pop-ups (such as the level-up "Hold to open Perk chart") sit in their own holder.
constexpr const char* kPromptHolder = "root.HUDNotificationsGroup_mc.PromptMessageHolder_mc";
}

namespace {
bool HudHidden() {
#if defined(SCINTILLA_AE)
    AE_GATE("bNativeHudText", false);
#endif
    auto* movie = HudMovie();
    GValue root;
    if (!movie || !movie->GetVariable(&root, "root") || !root.IsObject()) return false;
    const bool hidden = !Shown(root);
    static bool last = false;
    if (hidden != last) { spdlog::info("Vanilla HUD {}", hidden ? "hidden" : "shown"); last = hidden; }
    return hidden;
}
}

namespace {
// Finding out what the game calls the floating pin above a targeted person: this lists the HUD pieces whose names look like it.
bool FloatingName(const std::string& name) {
    std::string k = name;
    for (auto& c : k) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const char* part : {"float", "marker", "target", "indicator", "enemy", "recon", "actor", "npc", "overhead"})
        if (k.find(part) != std::string::npos) return true;
    return false;
}
void WalkFloating(GValue obj, const std::string& path, int depth, int& visits, std::vector<std::string>& seen) {
    if (!obj.IsObject() || depth > 5) return;
    const int n = static_cast<int>(Number(obj, "numChildren", 0));
    for (int i = 0; i < n && i < 40 && visits < 600; ++i) {
        GValue child;
        if (!obj.Invoke("getChildAt", &child, std::array<GValue, 1>{GValue(i)}) || !child.IsObject()) continue;
        ++visits;
        const auto name = Member(child, "name");
        const auto here = path + "." + (name.empty() ? "#" + std::to_string(i) : name);
        if (Shown(child) && FloatingName(name) && seen.size() < 80 && std::find(seen.begin(), seen.end(), here) == seen.end()) {
            seen.push_back(here);
            spdlog::info("HUD node {} at {:.0f},{:.0f} alpha {:.2f} scale {:.2f}, {} children", here, Number(child, "x", 0), Number(child, "y", 0),
                         Number(child, "alpha", 1), Number(child, "scaleX", 1), static_cast<int>(Number(child, "numChildren", 0)));
        }
        WalkFloating(child, here, depth + 1, visits, seen);
    }
}
void LogFloatingNodes(RE::Scaleform::GFx::Movie* movie) {
    static auto last = std::chrono::steady_clock::now();
    static std::vector<std::string> seen;
    static bool top = false;
    const auto now = std::chrono::steady_clock::now();
    if (now - last < std::chrono::milliseconds(700)) return;
    last = now;
    GValue root;
    if (!movie->GetVariable(&root, "root") || !root.IsObject()) return;
    if (!top) {
        top = true;
        const int n = static_cast<int>(Number(root, "numChildren", 0));
        for (int i = 0; i < n && i < 40; ++i) {
            GValue child;
            if (!root.Invoke("getChildAt", &child, std::array<GValue, 1>{GValue(i)}) || !child.IsObject()) continue;
            std::string line;
            const int m = static_cast<int>(Number(child, "numChildren", 0));
            for (int j = 0; j < m && j < 24; ++j) {
                GValue grand;
                if (child.Invoke("getChildAt", &grand, std::array<GValue, 1>{GValue(j)}) && grand.IsObject()) line += Member(grand, "name") + " ";
            }
            spdlog::info("HUD root child {} '{}' ({} children): {}", i, Member(child, "name"), m, line);
        }
    }
    int visits = 0;
    WalkFloating(root, "root", 0, visits, seen);
}
}

namespace {
// The game can leave its prompt's text in place after you look away, so ask what the crosshair is on.
std::atomic_bool pickSeen{ false }, pickEmpty{ false };
std::mutex pickGuard;
RE::ObjectRefHandle picked;
class PickWatch final : public RE::BSTEventSink<RE::PickRefUpdateEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::PickRefUpdateEvent& a_event, RE::BSTEventSource<RE::PickRefUpdateEvent>*) override {
        const bool empty = !a_event.pickRef;
        {
            std::scoped_lock lock{ pickGuard };
            picked = a_event.pickRef;
        }
        if (!empty) pickSeen = true;
        if (pickEmpty.exchange(empty) != empty) {
            static int logged = 0;
            if (logged < 12) { ++logged; spdlog::info("Crosshair pick {}", empty ? "cleared" : "set"); }
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};
bool LookedAway() {
    static PickWatch watch;
    static bool registered = false;
    if (!registered) {
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            static_cast<RE::BSTEventSource<RE::PickRefUpdateEvent>*>(player)->RegisterSink(&watch);
            registered = true;
        }
    }
    // Until a pick has been seen, leave the game's prompt as it is.
    return pickSeen && pickEmpty;
}

HudText ReadHudText(bool gamepad) {
#if defined(SCINTILLA_AE)
    AE_GATE("bNativeHudText", {});
#endif
    HudText out;
    auto* movie = HudMovie();
#if defined(SCINTILLA_AE)
    if (!movie) aeReadScope.Fail();
#endif
    if (!movie) return out;
    out.ok = true;
    LogFloatingNodes(movie);
    GValue v, f;
    if (Var(movie, kSubtitles, v) && Shown(v)) {
        if (v.GetMember("SubtitleText_tf", &f)) out.line = Trim(Member(f, "text"));
        if (v.GetMember("SpeakerName_tf", &f)) out.who = Trim(Member(f, "text"));
        out.subtitleShown = !out.line.empty();
    }
    if (Var(movie, kTutorial, v) && Shown(v)) {
        if (v.GetMember("TutorialText_tf", &f)) out.tutorial = Trim(Member(f, "text"));
        out.tutorialShown = !out.tutorial.empty();
    }
    if (Var(movie, kMessages, v)) {
        const int n = static_cast<int>(Number(v, "numChildren", 0));
        for (int i = 0; i < n && i < 16; ++i) {
            GValue item;
            if (!v.Invoke("getChildAt", &item, std::array<GValue, 1>{GValue(i)}) || !Shown(item)) continue;
            std::vector<std::string> parts;
            Texts(item, parts, 0);
            std::string text;
            for (const auto& p : parts) { if (!text.empty()) text += ' '; text += p; }
            if (!text.empty()) out.messages.push_back(text);
        }
    }
    if (Var(movie, kPromptHolder, v) && Shown(v)) {
        std::vector<std::string> parts;
        Texts(v, parts, 0);
        std::string all, text;
        for (const auto& p : parts) {
            all += '[' + p + ']';
            if (p.size() <= 2) continue;  // a button picture drawn with a letter, not words
            if (!text.empty()) text += ' ';
            text += p;
        }
        static std::string lastPrompt;
        static int loggedPrompts = 0;
        if (!all.empty() && all != lastPrompt && loggedPrompts < 12) {
            ++loggedPrompts;
            lastPrompt = all;
            spdlog::info("Game pop-up {}", all);
        }
        if (!text.empty()) out.messages.push_back(text);
    }
    const bool lookedAway = LookedAway();
    if (Var(movie, kRollover, v) && Shown(v) && !lookedAway) {
        if (v.GetMember("RolloverName_tf", &f) && Shown(f)) {
            out.rolloverName = Trim(Member(f, "text"));
            const auto color = static_cast<std::uint32_t>(Number(f, "textColor", 0xFFFFFF));
            out.crime = ((color >> 16) & 0xFF) > 0xB0 && ((color >> 8) & 0xFF) < 0x60 && (color & 0xFF) < 0x60;
        }
        const auto add = [&](const GValue& h, const char* padMember) {
            GValue vis;
            if (!h.IsObject() || !h.GetMember("ButtonVisible", &vis) || !vis.IsBoolean() || !vis.GetBoolean()) return;
            std::string label;
            GValue field;
            if (h.GetMember("textField_tf", &field) && field.IsObject()) label = Trim(Member(field, "text"));
            if (label.empty() || label[0] == '$') label = Untranslate(Trim(Member(h, "ButtonText")));
            if (label.empty() || out.keys.size() >= 8) return;
            for (const auto& k : out.keys) if (k.second == label) return;
            std::string key = gamepad ? Member(h, padMember) : Member(h, "PCKey");
            if (gamepad && key.starts_with("Xenon_")) key = "gp:" + key.substr(6);
            while (!key.empty() && (key.back() == ')' || key.back() == ' ')) key.pop_back();
            out.keys.emplace_back(key, label);
        };
        GValue bar;
        if (v.GetMember("ButtonHintBar_mc", &bar) && bar.IsObject() && Shown(bar)) {
            std::function<void(GValue, int)> collect = [&](GValue clip, int depth) {
                const int n = static_cast<int>(Number(clip, "numChildren", 0));
                for (int i = 0; i < n && i < 16; ++i) {
                    GValue hint, text;
                    if (!clip.Invoke("getChildAt", &hint, std::array<GValue, 1>{GValue(i)}) || !hint.IsObject() || !Shown(hint)) continue;
                    if (hint.GetMember("textField_tf", &text) && text.IsObject()) add(hint, "ControllerButton");
                    else if (depth < 3) collect(hint, depth + 1);
                }
            };
            collect(bar, 0);
        }
        if (out.keys.empty() && !out.rolloverName.empty()) {
            for (const char* name : {"ActivateButton", "PlayHolotapeButton"}) {
                GValue data;
                if (v.GetMember(name, &data) && data.IsObject()) add(data, "XenonButton");
            }
        }
        {
            static int logged = 0;
            static std::string lastName;
            if (logged < 12 && !out.rolloverName.empty() && out.rolloverName != lastName) {
                std::string list;
                for (const auto& [k, l] : out.keys) list += (list.empty() ? "" : ", ") + (k.empty() ? std::string("?") : k) + ") " + l;
                spdlog::info("Rollover '{}': {} button hints [{}]", out.rolloverName, out.keys.size(), list);
                lastName = out.rolloverName;
                ++logged;
            }
        }
        out.rolloverShown = !out.rolloverName.empty() || !out.keys.empty();
    }
    return out;
}

void ShrinkVanillaText(bool hide, bool keepSubtitles) {
#if defined(SCINTILLA_AE)
    if (!AE::Enabled("bHideVanilla") || !AE::Enabled("bNativeHudText")) return;
#endif
    auto* movie = HudMovie();
    if (!movie) return;
    for (const char* path : {kSubtitles, kTutorial, kMessages, kRollover, kPromptHolder}) {
        GValue v;
        if (!Var(movie, path, v)) continue;
        const double want = hide && !(keepSubtitles && path == kSubtitles) ? 0.001 : 1.0;
        if (std::abs(Number(v, "scaleX", 1.0) - want) > 0.0005) {
            v.SetMember("scaleX", GValue(want));
            v.SetMember("scaleY", GValue(want));
        }
    }
}

namespace {
constexpr const char* kCrosshair = "root.CenterGroup_mc.HUDCrosshair_mc";
constexpr const char* kCrosshairBase = "root.CenterGroup_mc.HUDCrosshair_mc.CrosshairBase_mc";
constexpr const char* kCrosshairTicks = "root.CenterGroup_mc.HUDCrosshair_mc.CrosshairBase_mc.CrosshairTicks_mc";
constexpr const char* kCrosshairClips = "root.CenterGroup_mc.HUDCrosshair_mc.CrosshairBase_mc.CrosshairClips_mc";
}

Json ReadCrosshair() {
#if defined(SCINTILLA_AE)
    AE_GATE("bCrosshair", nullptr);
#endif
    auto* movie = HudMovie();
    GValue ticks, left, right, up, down;
    if (!Var(movie, kCrosshairTicks, ticks)) return nullptr;
    if (!ticks.GetMember("Left", &left) || !ticks.GetMember("Right", &right) || !left.IsObject() || !right.IsObject()) return nullptr;
    const double lx = Number(left, "x", 0), rx = Number(right, "x", 0);
    double uy = 0, dy = 0;
    if (ticks.GetMember("Up", &up) && up.IsObject()) uy = Number(up, "y", 0);
    if (ticks.GetMember("Down", &down) && down.IsObject()) dy = Number(down, "y", 0);
    const double radius = std::max(0.0, (rx - lx) / 2);
    double scale = 1920.0 / 1280.0;
    for (const char* path : {"root.CenterGroup_mc", kCrosshair, kCrosshairBase, kCrosshairTicks}) {
        GValue clip;
        if (Var(movie, path, clip)) scale *= Number(clip, "scaleX", 1.0);
    }
    static double logged = -1;
    static int lines = 0;
    if (lines < 40 && (logged < 0 || std::abs(radius - logged) > 4)) {
        spdlog::info("Vanilla crosshair ticks L {:.1f} R {:.1f} U {:.1f} D {:.1f}, shown {} -> radius {:.1f} (scale {:.3f}) spread {:.1f} px",
                     lx, rx, uy, dy, Shown(ticks), radius, scale, radius * scale);
        logged = radius;
        ++lines;
    }
    bool crossVisible = true;
    if (GValue cross, vis; Var(movie, kCrosshair, cross) && cross.GetMember("visible", &vis) && vis.IsBoolean())
        crossVisible = vis.GetBoolean();
    const bool reticle = crossVisible && Shown(ticks);
    bool dot = reticle;
    if (GValue clips; !dot && crossVisible && Var(movie, kCrosshairClips, clips) && Shown(clips)) {
        for (const char* name : {"Dot_Dot", "Standard_Dot"}) {
            GValue clip;
            if (clips.GetMember(name, &clip) && clip.IsObject() && Shown(clip)) { dot = true; break; }
        }
    }
    return Json{{"spread", std::round(radius * scale * 2) / 2}, {"reticle", reticle}, {"dot", dot}};
}

namespace {
constexpr const char* kFlashlight = "root.RightMeters_mc.FlashLightWidget_mc";
}

bool ReadFlashlight() {
#if defined(SCINTILLA_AE)
    AE_GATE("bFlashlight", false);
#endif
    auto* movie = HudMovie();
    GValue v, vis;
    if (!Var(movie, kFlashlight, v)) return false;
    return v.GetMember("visible", &vis) && vis.IsBoolean() && vis.GetBoolean() && Number(v, "alpha", 1.0) > 0.05;
}

constexpr const char* kCompass = "root.BottomCenterGroup_mc.CompassWidget_mc";
bool KeepInCompass(const std::string& name) { return name.rfind("AAF_", 0) == 0; }
void FadeCompassChildren(GValue& parent, bool hide, std::string& layout, int depth) {
    const int n = static_cast<int>(Number(parent, "numChildren", 0));
    for (int i = 0; i < n && i < 64; ++i) {
        GValue child;
        if (!parent.Invoke("getChildAt", &child, std::array<GValue, 1>{GValue(i)}) || !child.IsObject()) continue;
        const auto name = Member(child, "name");
        if (depth == 0 && name == "CompassBar_mc") {
            layout += "CompassBar_mc[ ";
            FadeCompassChildren(child, hide, layout, 1);
            layout += "] ";
            continue;
        }
        const bool keep = KeepInCompass(name);
        layout += (keep ? "+" : "-") + name + " ";
        if (keep) continue;
        const double want = hide ? 0.0 : 1.0;
        if (std::abs(Number(child, "alpha", 1.0) - want) > 0.01) child.SetMember("alpha", GValue(want));
    }
}
void ShrinkVanillaCompass(bool hide) {
#if defined(SCINTILLA_AE)
    if (!AE::Enabled("bHideVanilla") || !AE::Enabled("bCompass")) return;
#endif
    static std::string lastLayout;
    static int layoutLogs = 0;
    static bool missingLogged = false;
    auto* movie = HudMovie();
    if (!movie) return;
    GValue v;
    if (!Var(movie, kCompass, v)) {
        if (!missingLogged) { missingLogged = true; spdlog::warn("Vanilla compass clip not found; it stays visible"); }
        return;
    }
    std::string layout;
    FadeCompassChildren(v, hide, layout, 0);
    if (layout != lastLayout && layoutLogs < 20) {
        lastLayout = layout;
        ++layoutLogs;
        spdlog::info("Vanilla compass children ({}; + kept, - faded): {}", hide ? "hiding" : "showing", layout);
    }
}

void ShrinkVanillaFlashlight(bool hide) {
#if defined(SCINTILLA_AE)
    if (!AE::Enabled("bHideVanilla") || !AE::Enabled("bFlashlight")) return;
#endif
    auto* movie = HudMovie();
    GValue v;
    if (!Var(movie, kFlashlight, v)) return;
    const double want = hide ? 0.001 : 1.0;
    if (std::abs(Number(v, "scaleX", 1.0) - want) > 0.0005) {
        v.SetMember("scaleX", GValue(want));
        v.SetMember("scaleY", GValue(want));
    }
}

void HideVanillaCrosshair(bool hide) {
#if defined(SCINTILLA_AE)
    if (!AE::Enabled("bHideVanilla") || !AE::Enabled("bCrosshair")) return;
#endif
    auto* movie = HudMovie();
    GValue v;
    if (!Var(movie, kCrosshair, v)) return;
    const double want = hide ? 0.0 : 1.0;
    if (std::abs(Number(v, "alpha", 1.0) - want) > 0.01) v.SetMember("alpha", GValue(want));
}

namespace {
// Parts of the original HUD that Scintilla replaces. They are read where ours needs the game's own trigger,
// then shrunk out of sight (not suppressed, so the game keeps updating them).
constexpr const char* kCritMeter = "root.BottomCenterGroup_mc.CritMeter_mc";
constexpr const char* kPerkBoy = "root.BottomCenterGroup_mc.PerkVaultBoy_mc";
constexpr const char* kThreats = "root.CenterGroup_mc.ExplosiveIndicatorBase_mc";
constexpr const char* kPaBattery = "root.RightMeters_mc.PowerArmorLowBatteryWarning_mc";
constexpr const char* kReplacedClips[] = {
    kCritMeter, kPerkBoy, kThreats, kPaBattery,
    "root.CenterGroup_mc.DirectionalHitIndicatorBase_mc", "root.CenterGroup_mc.HitIndicator_mc",
    "root.TopRightGroup_mc.VaultBoyCondition_mc", "root.LeftMeters_mc.LocationText_mc",
    "root.RightMeters_mc.FatigueWarning_mc"};

bool ClipAt(RE::Scaleform::GFx::Movie* movie, const char* path, GValue& out) {
    return movie && movie->GetVariable(&out, path) && out.IsObject();
}
bool Part(const GValue& clip, const char* name) {
    GValue p;
    return clip.GetMember(name, &p) && p.IsObject() && Shown(p);
}
// First few changes only: enough to check these readers against the game.
void LogChange(std::string& last, int& lines, const std::string& now, const char* what) {
    if (now == last) return;
    last = now;
    if (lines < 30) { spdlog::info("Original HUD {}: {}", what, now.empty() ? "nothing" : now); ++lines; }
}
std::string Lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string FileName(const std::string& path) {
    const auto at = path.find_last_of("/\\");
    return Lower(at == std::string::npos ? path : path.substr(at + 1));
}
// The animation the perk pop-up has loaded, if any.
std::string LoadedSwf(GValue clip, int depth) {
    GValue info;
    if (clip.GetMember("loaderInfo", &info) && info.IsObject()) {
        const auto url = Member(info, "url");
        const auto low = Lower(url);
        if (low.ends_with(".swf") && low.find("hudmenu") == std::string::npos) return url;
    }
    if (depth >= 5) return {};
    const int n = static_cast<int>(Number(clip, "numChildren", 0));
    for (int i = 0; i < n && i < 16; ++i) {
        GValue child;
        if (!clip.Invoke("getChildAt", &child, std::array<GValue, 1>{GValue(i)}) || !child.IsObject()) continue;
        if (auto url = LoadedSwf(child, depth + 1); !url.empty()) return url;
    }
    return {};
}
std::string PerkNameFor(const std::string& url) {
    static std::string lastUrl, lastName;
    if (url == lastUrl) return lastName;
    lastUrl = url;
    lastName.clear();
    const auto file = FileName(url);
    if (auto* data = RE::TESDataHandler::GetSingleton()) {
        for (auto* perk : data->GetFormArray<RE::BGSPerk>()) {
            if (!perk || perk->swfFile.empty() || FileName(perk->swfFile.c_str()) != file) continue;
            if (auto name = Name(perk); !name.empty()) { lastName = name; break; }
        }
    }
    return lastName;
}

Json ReadExtras() {
    Json out{{"crit", nullptr}, {"threats", Json::array()}, {"fusionLow", false}, {"perk", nullptr}};
    auto* movie = HudMovie();
    if (!movie) return out;
    GValue clip;

    if (ClipAt(movie, kCritMeter, clip) && Shown(clip)) {
        GValue meter, inner;
        if (clip.GetMember("MeterBar_mc", &meter) && meter.IsObject()) {
            double value = Number(meter, "Percent", -1.0);
            if (value < 0 && meter.GetMember("MeterBarInternal_mc", &inner) && inner.IsObject()) value = Number(inner, "scaleX", -1.0);
            if (value > 1.0) value /= 100.0;
            if (value >= 0) out["crit"] = Round1(std::min(value, 1.0), 0.02);
        }
    }
    {
        static std::string last;
        static int lines = 0;
        LogChange(last, lines, out["crit"].is_null() ? "" : "shown", "critical meter");
    }

    std::string seen;
    if (ClipAt(movie, kThreats, clip) && Shown(clip)) {
        const int n = static_cast<int>(Number(clip, "numChildren", 0));
        for (int i = 0; i < n && i < 16; ++i) {
            GValue item, arrow;
            if (!clip.Invoke("getChildAt", &item, std::array<GValue, 1>{GValue(i)}) || !item.IsObject() || !Shown(item)) continue;
            if (!item.GetMember("Arrow_mc", &arrow) || !arrow.IsObject()) continue;
            const bool grenade = Part(item, "GrenadeIcon_mc"), car = Part(item, "CarIcon_mc"), mine = Part(item, "MineIcon_mc");
            const double x = Number(item, "x", 0), y = Number(item, "y", 0);
            const double turn = Number(item, "rotation", 0) + Number(arrow, "rotation", 0);
            seen += std::format("[x {:.0f} y {:.0f} turn {:.0f} grenade {} car {} mine {}]", std::round(x / 50) * 50,
                                std::round(y / 50) * 50, std::round(turn / 45) * 45, grenade, car, mine);
            // Mines already have their own warning.
            if (mine && !grenade && !car) continue;
            double angle = x * x + y * y > 100 ? std::atan2(x, -y) * 180.0 / std::numbers::pi : turn;
            angle = std::fmod(std::fmod(angle, 360.0) + 360.0, 360.0);
            out["threats"].push_back(Json{{"angle", static_cast<int>(std::lround(angle / 5.0) * 5) % 360},
                                          {"kind", car && !grenade ? "car" : "grenade"}});
        }
    }
    {
        static std::string last;
        static int lines = 0;
        LogChange(last, lines, seen, "explosive warnings");
    }

    out["fusionLow"] = ClipAt(movie, kPaBattery, clip) && Shown(clip);

    std::string url;
    if (ClipAt(movie, kPerkBoy, clip) && Shown(clip)) url = LoadedSwf(clip, 0);
    if (!url.empty()) out["perk"] = Json{{"name", PerkNameFor(url)}};
    {
        static std::string last;
        static int lines = 0;
        LogChange(last, lines, url.empty() ? "" : url + " -> " + PerkNameFor(url), "perk pop-up");
    }
    return out;
}

void HideReplacedClips(bool hide, bool hideBattery) {
#if defined(SCINTILLA_AE)
    if (!AE::Enabled("bHideVanilla") || !AE::Enabled("bNativeHudText")) return;
#endif
    auto* movie = HudMovie();
    if (!movie) return;
    for (const char* path : kReplacedClips) {
        GValue v;
        if (!ClipAt(movie, path, v)) continue;
        // The fusion core warning only appears in power armour, where the rest of the original HUD stays.
        const double want = (path == kPaBattery ? hideBattery : hide) ? 0.001 : 1.0;
        if (std::abs(Number(v, "scaleX", 1.0) - want) > 0.0005) {
            v.SetMember("scaleX", GValue(want));
            v.SetMember("scaleY", GValue(want));
        }
    }
}
}

namespace {
// Extended Dialogue Interface's list: ours is drawn from it and XDI keeps the controls.
// Its parts are made see-through rather than hidden, so it carries on working underneath.
bool ClipFlag(const GValue& v, const char* name) {
    GValue m;
    return v.IsObject() && v.GetMember(name, &m) && m.IsBoolean() && m.GetBoolean();
}

// One array element. Some CommonLib builds have no GetElement, and Scaleform also serves an array's items by index name.
template <class V>
bool ArrayItem(const V& array, std::uint32_t index, V* out) {
    if constexpr (requires { array.GetElement(index, out); }) {
        return array.GetElement(index, out);
    } else {
        const auto key = std::to_string(index);
        return array.GetMember(key.c_str(), out);
    }
}

// Screen position (0..1) just above the person being spoken to, or null when they are off screen.
Json SpeakerOnScreen() {
#if !defined(SCINTILLA_AE)
    return nullptr;  // The OG game library's MenuTopicManager address is unverified.
#else
    auto* topics = RE::MenuTopicManager::GetSingleton();
    auto* camera = RE::Main::WorldRootCamera();
    if (!topics || !camera) return nullptr;
    const auto speaker = topics->speaker.get();
    if (!speaker) return nullptr;
    auto p = speaker->data.location;
    p.z += 140.0F;
    const auto& m = camera->worldToCam;
    const double w = m[3][0] * p.x + m[3][1] * p.y + m[3][2] * p.z + m[3][3];
    if (w <= 0.00001) return nullptr;
    double x = (m[0][0] * p.x + m[0][1] * p.y + m[0][2] * p.z + m[0][3]) / w * 0.5 + 0.5;
    double y = (m[1][0] * p.x + m[1][1] * p.y + m[1][2] * p.z + m[1][3]) / w * 0.5 + 0.5;
    const auto& port = camera->port;
    if (std::abs(port.right - port.left) > 0.01) x = x * (port.right - port.left) + port.left;
    if (std::abs(port.top - port.bottom) > 0.01) y = y * (port.top - port.bottom) + port.bottom;
    y = 1.0 - y;
    if (x < 0 || x > 1 || y < 0 || y > 1) return nullptr;
    return Json::array({std::round(x * 200) / 200, std::round(y * 200) / 200});
#endif
}

Json ReadDialogue(bool replace) {
    static std::uintptr_t identity = 0;
    static std::map<std::string, double> hiddenFrom;  // each part's alpha before we touched it
    static bool missingLogged = false;
    static std::string lastSeen;
    static int lines = 0;
    auto* ui = RE::UI::GetSingleton();
    auto menu = ui && ui->GetMenuOpen(RE::BSFixedString("DialogueMenu")) ? ui->GetMenu(RE::BSFixedString("DialogueMenu")) : nullptr;
    if (!menu || !menu->uiMovie) {
        identity = 0;
        hiddenFrom.clear();
        return nullptr;
    }
    auto movie = menu->uiMovie;
    if (const auto now = reinterpret_cast<std::uintptr_t>(movie.get()); now != identity) {
        identity = now;
        hiddenFrom.clear();
    }
    GValue list, name, entries;
    if (!movie->GetVariable(&list, "root.List_mc") || !list.IsObject() || !movie->GetVariable(&name, "root.name_tf") ||
        !name.IsObject() || !list.GetMember("entryList", &entries) || !entries.IsArray()) {
        if (!missingLogged) {
            missingLogged = true;
            spdlog::warn("Dialogue menu has no Extended Dialogue Interface list; leaving the original box");
        }
        return nullptr;
    }
    const int parts = static_cast<int>(Number(list, "numChildren", 0));
    for (int i = 0; i < parts && i < 16; ++i) {
        GValue child;
        if (!list.Invoke("getChildAt", &child, std::array<GValue, 1>{GValue(i)}) || !child.IsObject()) continue;
        const auto id = Member(child, "name");
        if (replace) {
            const double alpha = Number(child, "alpha", 1.0);
            hiddenFrom.try_emplace(id, alpha);
            if (alpha != 0.0) child.SetMember("alpha", GValue(0.0));
        } else if (const auto it = hiddenFrom.find(id); it != hiddenFrom.end()) {
            child.SetMember("alpha", GValue(it->second));
        }
    }
    if (!replace) {
        if (!hiddenFrom.empty()) name.SetMember("visible", GValue(ClipFlag(list, "visible")));
        hiddenFrom.clear();
        return nullptr;
    }
    if (ClipFlag(name, "visible")) name.SetMember("visible", GValue(false));

    Json options = Json::array();
    const bool choosing = Shown(list) && entries.GetArraySize() > 0;
    for (std::uint32_t i = 0; choosing && i < entries.GetArraySize() && i < 40; ++i) {
        GValue entry;
        if (!ArrayItem(entries, i, &entry)) continue;
        if (entry.IsString()) {
            options.push_back(Json{{"text", Scintilla::DialogueText(ToUtf8(entry.GetString()), 0, 0)}});
            continue;
        }
        if (!entry.IsObject()) continue;
        Json option{{"text", Scintilla::DialogueText(Member(entry, "text"), static_cast<int>(Number(entry, "type", 0)),
                                                     static_cast<int>(Number(entry, "val", 0)))}};
        const auto tag = Scintilla::TagDialogue(static_cast<int>(Number(entry, "challengeLevel", 0)),
                                                static_cast<int>(Number(entry, "challengeResult", 0)),
                                                ClipFlag(entry, "isBarterOption"), ClipFlag(entry, "isInventoryOption"),
                                                ClipFlag(entry, "endsScene"));
        if (!tag.tag.empty()) option["tag"] = std::string(tag.tag);
        if (tag.level > 0) option["level"] = tag.level;
        if (ClipFlag(entry, "said")) option["said"] = true;
        options.push_back(std::move(option));
    }
    const int selected = choosing ? static_cast<int>(Number(list, "selectedIndex", -1)) : -1;
    const auto speaker = Trim(Member(name, "text"));
    // First few changes only: enough to check these readers against the game.
    const auto first = options.empty() ? std::string{} : options[0].value("text", std::string{}).substr(0, 40);
    const auto seen = std::format("{} replies, highlighted {}, first '{}', speaker '{}'", options.size(), selected, first, speaker);
    if (seen != lastSeen && lines < 60) {
        spdlog::info("Dialogue list: {}", seen);
        lastSeen = seen;
        ++lines;
    }
    Json out{{"speaker", speaker}, {"choices", choosing}, {"selected", selected}, {"options", std::move(options)}};
    if (auto at = SpeakerOnScreen(); !at.is_null()) out["lineAt"] = std::move(at);
    return out;
}
}

namespace {
// The favourites wheel. Ours is drawn from the player's favourites; the game's own menu keeps the controls underneath.
struct FavouriteItem {
    int slot = 0;
    RE::TESBoundObject* object = nullptr;
    std::uint32_t stackId = 0;
    std::uint32_t count = 0;
    bool equipped = false;
    const RE::ExtraDataList* extra = nullptr;
};

struct FavouriteKind { const char* group; const char* icon; const char* noun; };

FavouriteKind WeaponKind(const RE::TESObjectWEAP& weapon) {
    switch (TypeOf(weapon)) {
    case RE::WEAPON_TYPE::kGrenade: return {"grenade", "grenade", "Thrown explosive"};
    case RE::WEAPON_TYPE::kMine: return {"mine", "mine", "Proximity explosive"};
    case RE::WEAPON_TYPE::kGun:
        if (HasKeyword(weapon, {"WeaponTypePistol"})) return {"pistol", "pistol", "Pistol"};
        if (HasKeyword(weapon, {"WeaponTypeShotgun"})) return {"shotgun", "shotgun", "Shotgun"};
        if (HasKeyword(weapon, {"WeaponTypeHeavyGun", "WeaponTypeFlamer", "WeaponTypeMissileLauncher", "WeaponTypeMinigun"}))
            return {"heavy", "heavy", "Heavy weapon"};
        return {"rifle", "rifle", "Rifle"};
    default: return {"melee", "knife", "Melee weapon"};
    }
}

std::string ModLabel(std::string_view edid) {
    if (edid.starts_with("ap_Legendary")) return "LEGENDARY";
    const auto bar = edid.rfind('_');
    std::string out(bar == std::string_view::npos ? edid : edid.substr(bar + 1));
    for (auto& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
}

Json FavouriteMods(const RE::ExtraDataList* extra) {
    Json out = Json::array();
    auto* instance = extra ? extra->GetByType<RE::BGSObjectInstanceExtra>() : nullptr;
    if (!instance || !instance->values) return out;
    for (const auto& data : instance->GetIndexData()) {
        if (data.disabled || out.size() >= 6) continue;
        auto* mod = RE::TESForm::GetFormByID<RE::BGSMod::Attachment::Mod>(data.objectID);
        if (!mod) continue;
        auto* point = RE::detail::BGSKeywordGetTypedKeywordByIndex(RE::KeywordType::kAttachPoint, mod->attachPoint.keywordIndex);
        const char* edid = point ? point->GetFormEditorID() : nullptr;
        const auto name = CleanName(Name(mod), true);
        if (name.empty()) continue;
        out.push_back(Json::array({edid && *edid ? ModLabel(edid) : std::string("MOD"), name}));
    }
    return out;
}

std::string Fixed(double value, int places = 0) {
    char text[32];
    std::snprintf(text, sizeof text, "%.*f", places, value);
    return text;
}
Json Stat(const char* label, std::string value, int percent = 0) {
    return Json::array({label, std::move(value), std::clamp(percent, 0, 100)});
}


// While our wheel is up the right stick aims it, so look and movement are held back (and always given back afterwards).
void SetPlayerInputBlocked(bool block, bool& held) {
#if defined(SCINTILLA_AE)
    auto* controls = RE::PlayerControls::GetSingleton();
    if (!controls) { held = false; return; }
    if (block && !held) { controls->blockPlayerInput = true; held = true; spdlog::info("Favourites: player input held while the wheel is open"); }
    else if (!block && held) { controls->blockPlayerInput = false; held = false; spdlog::info("Favourites: player input released"); }
#else
    (void)block; (void)held;
#endif
}

// The pad, read straight from XInput so the wheel can be aimed like a radial menu and driven without the game's own menu.
struct PadReading { double x = 0, y = 0; WORD buttons = 0; bool connected = false; BYTE lt = 0, rt = 0; double lx = 0, ly = 0; };
[[maybe_unused]] PadReading ReadPad() {
    struct Pad { WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; };
    struct State { DWORD packet; Pad pad; };
    using Fn = DWORD(WINAPI*)(DWORD, State*);
    static Fn read = [] {
        for (const char* dll : {"xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll"}) {
            if (HMODULE module = LoadLibraryA(dll)) {
                if (FARPROC fn = GetProcAddress(module, "XInputGetState")) return reinterpret_cast<Fn>(reinterpret_cast<void*>(fn));
            }
        }
        return static_cast<Fn>(nullptr);
    }();
    PadReading best;
    if (!read) return best;
    static std::mutex slotGuard;
    static Scintilla::Pad::Slots slots;
    std::scoped_lock slotLock{slotGuard};
    const double now = static_cast<double>(GetTickCount64()) / 1000.0;
    for (DWORD index = 0; index < 4; ++index) {
        if (!slots.Ask(index, now)) continue;
        State state{};
        const bool connected = read(index, &state) == 0;
        slots.Answer(index, connected, now);
        if (!connected) continue;
        best.connected = true;
        best.buttons |= state.pad.buttons;
        best.lt = std::max(best.lt, state.pad.lt);
        best.rt = std::max(best.rt, state.pad.rt);
        const double x = state.pad.rx / 32767.0, y = state.pad.ry / 32767.0;
        if (std::hypot(x, y) > std::hypot(best.x, best.y)) { best.x = x; best.y = y; }
        const double lx = state.pad.lx / 32767.0, ly = state.pad.ly / 32767.0;
        if (std::hypot(lx, ly) > std::hypot(best.lx, best.ly)) { best.lx = lx; best.ly = ly; }
    }
    return best;
}
[[maybe_unused]] constexpr WORD kPadUp = 0x0001, kPadDown = 0x0002, kPadLeft = 0x0004, kPadRight = 0x0008, kPadA = 0x1000, kPadB = 0x2000, kPadX = 0x4000;

// The wheel's groups in the order the view lays them out, each holding its quick-key slots.
[[maybe_unused]] std::vector<std::vector<int>> WheelGroups(const std::map<int, std::string>& groupOf) {
    static const std::array<const char*, 10> order{"rifle", "pistol", "shotgun", "heavy", "melee", "grenade", "mine", "aid", "apparel", "other"};
    std::vector<std::vector<int>> groups;
    for (const char* name : order) {
        std::vector<int> list;
        for (const auto& [slot, group] : groupOf) {
            const bool known = std::any_of(order.begin(), order.end(), [&](const char* o) { return group == o; });
            if (group == name || (!known && std::string_view(name) == "other")) list.push_back(slot);
        }
        if (!list.empty()) groups.push_back(std::move(list));
    }
    return groups;
}
// Which favourite sits at this angle (degrees, screen space: 0 is right, 90 is down)? Mirrors the layout the view draws.
[[maybe_unused]] int WheelPick(const std::map<int, std::string>& groupOf, double angle) {
    const auto groups = WheelGroups(groupOf);
    if (groups.empty()) return -1;
    const auto weight = [](size_t n) { return n == 1 ? 1.0 : n == 2 ? 1.5 : 2.0; };
    double total = 0;
    for (const auto& g : groups) total += weight(g.size());
    const double unit = std::min(360.0 / total, 90.0);
    const double span = total * unit;
    const double start = span < 359 ? -90 - span / 2 : -90 - weight(groups[0].size()) * unit / 2;
    double rel = std::fmod(angle - start, 360.0);
    if (rel < 0) rel += 360.0;
    if (rel >= span) return rel - span < 360.0 - rel ? groups.back().back() : groups.front().front();
    double at = 0;
    for (const auto& g : groups) {
        const double width = weight(g.size()) * unit;
        if (rel < at + width) {
            const size_t index = std::min(g.size() - 1, static_cast<size_t>((rel - at) / (width / g.size())));
            return g[index];
        }
        at += width;
    }
    return groups.back().back();
}
Json ReadFavourites(bool replace, [[maybe_unused]] bool asList) {
#if !defined(SCINTILLA_AE)
    replace = false;  // the wheel drives the game's quick keys, which the 1.10 builds' headers do not expose: the game's own menu stays
#endif
    static std::uintptr_t identity = 0;
    static double hiddenFrom = -1;
    [[maybe_unused]] static bool flagsLogged = false, locked = false, padMode = false, padSeeded = false, padLogged = false, chosenSet = false;
    [[maybe_unused]] static WORD prevButtons = 0;
    [[maybe_unused]] static int chosen = -1;
    static std::string lastSeen;
    static int lines = 0;
    auto* ui = RE::UI::GetSingleton();
    auto menu = ui && ui->GetMenuOpen(RE::BSFixedString("FavoritesMenu")) ? ui->GetMenu(RE::BSFixedString("FavoritesMenu")) : nullptr;
    if (!menu || !menu->uiMovie) {
        identity = 0;
        hiddenFrom = -1;
        flagsLogged = padMode = padSeeded = padLogged = chosenSet = false;
        chosen = -1;
        SetPlayerInputBlocked(false, locked);
        return nullptr;
    }
    auto movie = menu->uiMovie;
    if (const auto now = reinterpret_cast<std::uintptr_t>(movie.get()); now != identity) {
        identity = now;
        hiddenFrom = -1;
        flagsLogged = padMode = padSeeded = padLogged = chosenSet = false;
        chosen = -1;
    }
    if (!flagsLogged) {
        flagsLogged = true;
        spdlog::info("Favourites menu flags: pauses game {}, menu context {}, uses cursor {}, modal {}", menu->menuFlags.all(RE::UI_MENU_FLAGS::kPausesGame),
                     menu->menuFlags.all(RE::UI_MENU_FLAGS::kUsesMenuContext), menu->menuFlags.all(RE::UI_MENU_FLAGS::kUsesCursor), menu->menuFlags.all(RE::UI_MENU_FLAGS::kModal));
    }
    // Made see-through rather than hidden, so the game's menu carries on handling the controls.
    GValue root;
    if (movie->GetVariable(&root, "root") && root.IsObject()) {
        if (replace) {
            const double alpha = Number(root, "alpha", 1.0);
            if (hiddenFrom < 0) hiddenFrom = alpha;
            if (alpha != 0.0) root.SetMember("alpha", GValue(0.0));
        } else if (hiddenFrom >= 0) {
            root.SetMember("alpha", GValue(hiddenFrom));
            hiddenFrom = -1;
        }
    }
    SetPlayerInputBlocked(replace, locked);
    if (!replace) return nullptr;

    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !player->inventoryList) return nullptr;
    const auto equipped = ReadEquipped(*player);
    const auto inventory = ReadInventory(*player, equipped);

    std::map<int, FavouriteItem> found;
    std::map<const RE::TESBoundObject*, int> owned;
    {
        auto& list = *player->inventoryList;
        RE::BSAutoReadLock lock{list.rwLock};
        for (auto& item : list.data) {
            if (!item.object) continue;
            owned[item.object] += static_cast<int>(item.GetCount());
            std::uint32_t id = 0;
            for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++id) {
                auto* favourite = stack->extra ? stack->extra->GetByType<RE::ExtraFavorite>() : nullptr;
                if (!favourite) continue;
                const int slot = favourite->quickkeyIndex;
                if (slot < 0 || slot > 11 || found.contains(slot)) continue;
                found[slot] = {slot, item.object, id, stack->GetCount(), stack->IsEquipped(), stack->extra.get()};
            }
        }
    }

    Json slots = Json::array();
    for (const auto& [slot, fav] : found) {
        std::uint32_t id = 0;
        std::string name;
        {
            auto& list = *player->inventoryList;
            RE::BSAutoReadLock lock{list.rwLock};
            for (auto& item : list.data) {
                if (item.object != fav.object) continue;
                if (const char* text = item.GetDisplayFullName(fav.stackId); text && *text) name = CleanName(ToUtf8(text), true);
                break;
            }
        }
        if (name.empty()) name = CleanName(Name(fav.object), true);
        Json entry{{"k", slot}, {"n", name}, {"eq", fav.equipped}, {"a", "EQUIP"}};
        Json stats = Json::array();
        auto* weapon = fav.object->As<RE::TESObjectWEAP>();
        auto* armor = fav.object->As<RE::TESObjectARMO>();
        auto* aid = fav.object->As<RE::AlchemyItem>();
        if (weapon) {
            const auto kind = WeaponKind(*weapon);
            const auto& data = weapon->weaponData;
            entry["g"] = kind.group;
            entry["ic"] = kind.icon;
            std::string desc = kind.noun;
            if (data.ammo && IsGun(*weapon)) {
                const int reserve = owned.contains(data.ammo) ? owned[data.ammo] : 0;
                const auto ammoName = CleanName(Name(data.ammo), true);
                if (!ammoName.empty()) desc += " · " + ammoName;
                entry["c"] = fav.equipped && equipped.weapon == weapon && equipped.clipMax > 0
                    ? std::format("{} / {}", equipped.clip, reserve) : std::to_string(reserve);
                entry["cl"] = "AMMO";
            } else if (std::string_view(kind.group) == "grenade" || std::string_view(kind.group) == "mine") {
                entry["c"] = std::to_string(owned.contains(fav.object) ? owned[fav.object] : fav.count);
                entry["cl"] = "COUNT";
            }
            entry["d"] = desc;
            if (data.attackDamage > 0) stats.push_back(Stat("DAMAGE", std::to_string(data.attackDamage), data.attackDamage * 100 / 120));
            if (IsGun(*weapon)) {
                if (data.maxRange > 0) stats.push_back(Stat("RANGE", Fixed(data.maxRange / 70.0), static_cast<int>(data.maxRange / 70.0 / 2.5)));
                if (data.ammoCapacity > 0) stats.push_back(Stat("MAGAZINE", std::to_string(data.ammoCapacity), data.ammoCapacity * 100 / 100));
            } else if (std::string_view(kind.group) == "melee") {
                if (data.reach > 0) stats.push_back(Stat("REACH", Fixed(data.reach, 1), static_cast<int>(data.reach * 50)));
                if (data.speed > 0) stats.push_back(Stat("SPEED", Fixed(data.speed, 2), static_cast<int>(data.speed * 60)));
            }
            stats.push_back(Stat("WEIGHT", Fixed(data.weight, 1)));
            entry["m"] = FavouriteMods(fav.extra);
        } else if (armor) {
            entry["g"] = "apparel";
            entry["ic"] = "apparel";
            entry["d"] = "Apparel";
            if (armor->armorData.rating > 0) stats.push_back(Stat("ARMOUR", std::to_string(armor->armorData.rating / 100), armor->armorData.rating / 100));
            stats.push_back(Stat("WEIGHT", Fixed(armor->armorData.weight, 1)));
            entry["m"] = FavouriteMods(fav.extra);
        } else if (aid) {
            const auto kind = Classify(*aid, name);
            entry["g"] = "aid";
            const std::string_view type = kind.first, shape = kind.second;
            entry["ic"] = shape == "syringe" ? "stimpak" : shape == "ivbag" ? "radaway" : shape == "bottle" ? "nuka" : shape == "food" ? "food" : "chem";
            entry["d"] = type == "med" ? "Medicine" : type == "chem" ? "Chem" : type == "food" ? "Food" : "Drink";
            entry["a"] = "USE";
            entry["c"] = std::to_string(owned.contains(fav.object) ? owned[fav.object] : fav.count);
            entry["cl"] = "COUNT";
            stats.push_back(Stat("WEIGHT", Fixed(aid->GetFormWeight(), 1)));
        } else {
            entry["g"] = "other";
            entry["ic"] = "chem";
            entry["d"] = "Item";
            entry["a"] = "USE";
            entry["c"] = std::to_string(owned.contains(fav.object) ? owned[fav.object] : fav.count);
            entry["cl"] = "COUNT";
        }
        entry["s"] = std::move(stats);
        slots.push_back(std::move(entry));
    }

    // With a pad the wheel is driven here (the game's own menu is told to ignore the controls): the right stick aims,
    // left/right on the D-pad step round, A or X use the item, B closes. Without one the game's menu is left in charge.
    [[maybe_unused]] std::map<int, std::string> groupOf;
    for (const auto& s : slots) groupOf[s.value("k", 0)] = s.value("g", std::string("other"));
#if defined(SCINTILLA_AE)
    const auto pad = ReadPad();
    if (!padSeeded) {
        padSeeded = true;
        prevButtons = pad.buttons;
        padMode = pad.connected && (pad.buttons != 0 || std::hypot(pad.x, pad.y) > 0.3);
    } else if (!padMode && pad.connected && (pad.buttons != prevButtons || std::hypot(pad.x, pad.y) > 0.45)) {
        padMode = true;
        prevButtons = pad.buttons;
    }
    if (padMode && !padLogged) { padLogged = true; spdlog::info("Favourites: pad in use, the wheel takes the controls"); }
    menu->inputEventHandlingEnabled = !padMode;

    const WORD pressed = padMode ? static_cast<WORD>(pad.buttons & static_cast<WORD>(~prevButtons)) : static_cast<WORD>(0);
    bool close = (pressed & kPadB) != 0;
    int selected = -1;
    if (!found.empty()) {
        if (!chosenSet || !found.contains(chosen)) {
            chosen = found.begin()->first;
            for (const auto& g : WheelGroups(groupOf)) if (!g.empty()) { chosen = g.front(); break; }
            chosenSet = true;
        }
        if (padMode) {
            if (!asList && std::hypot(pad.x, pad.y) > 0.45) chosen = WheelPick(groupOf, std::atan2(-pad.y, pad.x) * 180.0 / std::numbers::pi);
            std::vector<int> ring;
            for (const auto& g : WheelGroups(groupOf)) ring.insert(ring.end(), g.begin(), g.end());
            const auto at = std::find(ring.begin(), ring.end(), chosen);
            if (!ring.empty() && at != ring.end()) {
                const auto n = static_cast<int>(ring.size()), i = static_cast<int>(at - ring.begin());
                if (pressed & (kPadRight | kPadDown)) chosen = ring[(i + 1) % n];
                else if (pressed & (kPadLeft | kPadUp)) chosen = ring[(i + n - 1) % n];
            }
            if (pressed & (kPadA | kPadX)) {
#if defined(SCINTILLA_AE)
                if (auto* favourites = RE::FavoritesManager::GetSingleton()) {
                    const bool used = favourites->UseQuickkeyItem(static_cast<std::uint32_t>(chosen));
                    spdlog::info("Favourites: quick key {} used from the wheel: {}", chosen + 1, used);
                }
#endif
                close = true;
            }
        }
        selected = chosen;
    }
    if (padMode) {
        if (close) {
            if (auto* queue = RE::UIMessageQueue::GetSingleton()) queue->AddMessage(RE::BSFixedString("FavoritesMenu"), RE::UI_MESSAGE_TYPE::kHide);
        }
        prevButtons = pad.buttons;
    }
#else
    const int selected = found.empty() ? -1 : found.begin()->first;
#endif

    Json out{{"slots", std::move(slots)}, {"selected", selected}};
    if (equipped.weapon) {
        const auto kind = WeaponKind(*equipped.weapon);
        Json now{{"n", inventory.weaponName.empty() ? CleanName(Name(equipped.weapon), true) : inventory.weaponName}, {"ic", kind.icon}};
        if (equipped.clipMax > 0) { now["c"] = std::format("{} / {}", equipped.clip, inventory.ammo); now["cl"] = "AMMO"; }
        else if (std::string_view(kind.group) == "melee") now["c"] = "MELEE";
        out["equipped"] = std::move(now);
    }
    const auto seen = std::format("{} favourites, highlighted slot {}, first '{}'", found.size(), selected,
                                  out["slots"].empty() ? std::string{} : out["slots"][0].value("n", std::string{}));
    if (seen != lastSeen && lines < 40) {
        spdlog::info("Favourites: {}", seen);
        lastSeen = seen;
        ++lines;
    }
    return out;
}
}

NativeHudSnapshot CaptureNativeHud(const NativeHudRequest& request) {
    static std::uintptr_t movieIdentity = 0;
    static NativeHudRequest appliedHiding;
    NativeHudSnapshot snapshot;
#if defined(SCINTILLA_AE)
    if (!request.capture && !request.hideCompass && !appliedHiding.hideText && !appliedHiding.hideCrosshair &&
        !appliedHiding.hideFlashlight && !appliedHiding.hideCompass && !appliedHiding.hideExtras && !appliedHiding.hidePaBattery && !appliedHiding.dialogue && !appliedHiding.favourites) {
#else
    if (!request.capture && !appliedHiding.hideText && !appliedHiding.hideCrosshair && !appliedHiding.hideFlashlight &&
        !appliedHiding.hideCompass && !appliedHiding.hideExtras && !appliedHiding.hidePaBattery && !appliedHiding.dialogue &&
        !appliedHiding.favourites) {
#endif
        snapshot.visibilityApplied = true;
        return snapshot;
    }
    auto* ui = RE::UI::GetSingleton();
    if (!ui || nativeHudLoading.load()) return snapshot;
    for (const char* name : {"MainMenu", "LoadingMenu", "FaderMenu"})
        if (ui->GetMenuOpen(RE::BSFixedString(name))) return snapshot;
    auto menu = ui->GetMenu(RE::BSFixedString("HUDMenu"));
    if (!menu || !menu->uiMovie) {
        movieIdentity = 0;
        appliedHiding = {};
        snapshot.visibilityApplied = true;
        return snapshot;
    }
    auto movie = menu->uiMovie;
    const auto identity = reinterpret_cast<std::uintptr_t>(movie.get());
    if (identity != movieIdentity) { movieIdentity = identity; appliedHiding = {}; }
    struct MovieScope {
        explicit MovieScope(RE::Scaleform::GFx::Movie* value) { activeHudMovie = value; }
        ~MovieScope() { activeHudMovie = nullptr; }
    } scope(movie.get());
    if (request.capture) {
        snapshot.text = ReadHudText(request.gamepad);
        snapshot.crosshair = ReadCrosshair();
        snapshot.flashlight = ReadFlashlight();
        snapshot.hidden = HudHidden();
#if defined(SCINTILLA_AE)
        if (AE::Enabled("bNativeHudText") && AE::Enabled("bHideVanilla")) snapshot.extras = ReadExtras();
#else
        snapshot.extras = ReadExtras();
#endif
    }
    if (request.hideText || appliedHiding.hideText) ShrinkVanillaText(request.hideText, request.keepSubtitles);
    if (request.hideCrosshair || appliedHiding.hideCrosshair) HideVanillaCrosshair(request.hideCrosshair);
    if (request.hideFlashlight || appliedHiding.hideFlashlight) ShrinkVanillaFlashlight(request.hideFlashlight);
    if (request.hideCompass || appliedHiding.hideCompass) ShrinkVanillaCompass(request.hideCompass);
    if (request.hideExtras || appliedHiding.hideExtras || request.hidePaBattery || appliedHiding.hidePaBattery)
        HideReplacedClips(request.hideExtras, request.hidePaBattery);
    if (request.dialogue || appliedHiding.dialogue) snapshot.dialogue = ReadDialogue(request.dialogue);
    if (request.favourites || appliedHiding.favourites) snapshot.favourites = ReadFavourites(request.favourites, request.favouritesList);
    appliedHiding = request;
    snapshot.visibilityApplied = true;
    return snapshot;
}

void ScheduleNativeHud() {
    const auto* tasks = F4SE::GetTaskInterface();
    if (!tasks) { nativeHud.CancelQueue(); return; }
    try {
        tasks->AddUITask([] {
            const auto work = nativeHud.Begin();
            if (!work) return;
            std::optional<NativeHudSnapshot> result;
            try { result = CaptureNativeHud(work->request); }
            catch (const std::exception& e) { spdlog::error("Native HUD UI capture failed: {}", e.what()); }
            catch (...) { spdlog::error("Native HUD UI capture failed"); }
            if (nativeHud.Complete(*work, std::move(result))) ScheduleNativeHud();
        });
    } catch (...) { nativeHud.CancelQueue(); throw; }
}
}


NativeHudSnapshot LatestNativeHud() { return nativeHud.Latest().value_or(NativeHudSnapshot{}); }

unsigned PadButtons() { return ReadPad().buttons; }

std::optional<std::array<double, 2>> PromptPlace()
{
#if defined(SCINTILLA_AE)
    auto* pc = RE::PlayerCamera::GetSingleton();
    if (!pc || !pc->currentState || pc->currentState->id.get() != RE::CameraStates::k3rdPerson) return std::nullopt;
    RE::ObjectRefHandle handle;
    {
        std::scoped_lock lock{ pickGuard };
        handle = picked;
    }
    const auto ref = handle.get();
    auto* model = ref ? ref->Get3D() : nullptr;
    auto* camera = RE::Main::WorldRootCamera();
    if (!model || !camera) return std::nullopt;
    const auto& bound = model->worldBound;
    // Doors and people are tall: the box goes a little above their middle, not above their top.
    const double above = bound.center.z + std::min(static_cast<double>(bound.fRadius), 40.0) + 4.0;
    const auto at = Scintilla::Damage::Project(camera->worldToCam, bound.center.x, bound.center.y, above);
    if (!at) return std::nullopt;
    static int logged = 0;
    if (logged < 6) {
        ++logged;
        spdlog::info("Prompt: floating at {:.2f}, {:.2f} over {:08X}", at->x, at->y, ref->GetFormID());
    }
    return std::array<double, 2>{ std::clamp(at->x, 0.12, 0.88), std::clamp(at->y, 0.2, 0.85) };
#else
    return std::nullopt;
#endif
}
void RequestNativeHud(NativeHudRequest request) {
#if defined(SCINTILLA_AE)
    request.hideText &= AE::Enabled("bHideVanilla") && AE::Enabled("bNativeHudText");
    request.hideCrosshair &= AE::Enabled("bHideVanilla") && AE::Enabled("bCrosshair");
    request.hideFlashlight &= AE::Enabled("bHideVanilla") && AE::Enabled("bFlashlight");
    request.hideCompass &= AE::Enabled("bHideVanilla") && AE::Enabled("bCompass");
    request.hideExtras &= AE::Enabled("bHideVanilla") && AE::Enabled("bNativeHudText");
    request.hidePaBattery &= AE::Enabled("bHideVanilla") && AE::Enabled("bNativeHudText");
    request.dialogue &= AE::Enabled("bHideVanilla") && AE::Enabled("bNativeHudText");
    request.favourites &= AE::Enabled("bHideVanilla");
    request.capture &= AE::Enabled("bNativeHudText") || AE::Enabled("bCrosshair") || AE::Enabled("bFlashlight");
#endif
    if (nativeHud.Submit(request)) ScheduleNativeHud();
}
void ResetNativeHud() { nativeHud.Reset(); }
void SetNativeHudLoading(bool loading) {
    nativeHudLoading.store(loading);
    nativeHud.Reset();
}

void LogXpSettings() {
    auto* settings = RE::GameSettingCollection::GetSingleton();
    if (!settings) return;
    for (const char* name : {"fXPLevelUpBase", "fXPLevelUpMult", "iXPLevelUpBase", "iXPLevelUpMult", "fXPLevelUp"}) {
        auto* setting = settings->GetSetting(name);
        if (!setting) continue;
        if (setting->GetType() == RE::Setting::SETTING_TYPE::kFloat) spdlog::info("Game setting {} = {}", name, setting->GetFloat());
        else if (setting->GetType() == RE::Setting::SETTING_TYPE::kInt) spdlog::info("Game setting {} = {}", name, setting->GetInt());
    }
}
#if defined(SCINTILLA_AE)
void LogAeSelfCheck(const Json& snapshot, const Pipboy::Snapshot& pip) {
    spdlog::info("AE self-check: runtime {}; F4SE {}; PrismaUI V12 ABI 139 acquired", AE::runtime, AE::f4seVersion);
    for (const char* key : {"level", "hp", "hpMax", "ap", "apMax", "rads", "weapon", "clip", "clipMax", "reserve", "survival", "food", "water", "sleep"}) {
        if (snapshot.contains(key)) spdlog::info("AE self-check: {} = {}", key, snapshot[key].dump());
    }
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) { spdlog::warn("AE self-check: player unavailable"); return; }
    const auto pos = player->data.location;
    spdlog::info("AE self-check: position x={} y={} z={}; player angle z={} degrees", pos.x, pos.y, pos.z,
        player->data.angle.z * 180.0 / std::numbers::pi);
    auto* cell = player->GetParentCell();
    spdlog::info("AE self-check: cell='{}'; worldspace='{}'", Name(cell), Name(cell ? cell->worldSpace : nullptr));
    if (AE::Enabled("bCompass")) {
        auto* camera = RE::Main::WorldRootCamera();
        if (camera) {
            const auto& m = camera->worldToCam;
            spdlog::info("AE self-check: camera heading={} degrees; HUD heading={}",
                std::fmod(std::atan2(m[3][0], m[3][1]) * 180.0 / std::numbers::pi + 360.0, 360.0), Heading());
        } else spdlog::warn("AE self-check: camera unavailable");
    } else spdlog::info("AE self-check: camera/compass disabled");
    spdlog::info("AE self-check: Pip-Boy enabled={} connected={} quests={} markers={} locations={}",
        AE::Enabled("bPipboyFeed"), pip.connected, pip.quests.size(), pip.markers.size(), pip.locations.size());
    if (AE::Enabled("bCompass") && pip.connected && cell && cell->IsExterior()) {
        const Pipboy::Location* nearest = nullptr;
        double distance = 1e30;
        for (const auto& loc : pip.locations) {
            if (!loc.visible || loc.name.empty()) continue;
            const double d = std::hypot(loc.x - pos.x, loc.y - pos.y) / 70.0;
            if (d < distance) { distance = d; nearest = &loc; }
        }
        if (nearest) {
            auto z = MapMarkerZ(nearest->markerFormId);
            spdlog::info("AE self-check: nearest map location='{}' distance={} m dz={} m", nearest->name, distance,
                z ? std::to_string((*z - pos.z) / 70.0) : "unavailable/disabled");
        } else spdlog::info("AE self-check: nearest map location unavailable");
    } else spdlog::info("AE self-check: nearest map location unavailable (feed/interior/disabled)");
    if (AE::Enabled("bEnemies") || AE::Enabled("bCompanions")) {
        auto* lists = RE::ProcessLists::GetSingleton();
        if (lists) spdlog::info("AE self-check: actors high={} middle-high={}", lists->highActorHandles.size(), lists->middleHighActorHandles.size());
        else spdlog::warn("AE self-check: actor lists unavailable");
    } else spdlog::info("AE self-check: actor lists disabled");
    spdlog::info("AE self-check: {}", AE::modDetection);
}
#endif
}

#include "TransferMenu.inl"

namespace Scintilla::Live {
Json ReadStats(const Raw& raw) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* av = RE::ActorValue::GetSingleton();
    if (!player || !av) return nullptr;
    // The game keeps what armour gives apart from the player's own resistance, so the worn pieces are added up here.
    float ballistic = 0, energy = 0, rads = 0, poison = 0;
    int caps = 0;
    if (player->inventoryList) {
        auto& inventory = *player->inventoryList;
        RE::BSAutoReadLock lock{inventory.rwLock};
        for (auto& item : inventory.data) {
            if (!item.object) continue;
            if (item.object->GetFormID() == 0x0000000F) { caps += static_cast<int>(item.GetCount()); continue; }
            if (!item.object->As<RE::TESObjectARMO>()) continue;
            for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                if (!stack->IsEquipped()) continue;
                RE::BSScrapArray<RE::BSTTuple<std::uint32_t, float>> resist;
                Transfer::Engine::FillResistTypeInfo(item, stack, resist, 1.0F);
                for (const auto& type : resist) {
                    // PipboyInventoryUtils damage type positions: 1 physical, 2 poison, 4 energy, 6 radiation.
                    if (type.first == 1) ballistic += type.second;
                    else if (type.first == 2) poison += type.second;
                    else if (type.first == 4) energy += type.second;
                    else if (type.first == 6) rads += type.second;
                }
            }
        }
    }
    Json boosted = Json::array();
    const auto figure = [&](const char* name, RE::ActorValueInfo* info, float worn) {
        const float now = Value(*player, info);
        // Above its lasting value means a chem or another passing effect is raising it.
        if (now > Permanent(*player, info) + 0.5F) boosted.push_back(name);
        return std::max(0L, std::lround(now + worn));
    };
    const auto [into, need] = Scintilla::XpWithin(raw.level, raw.experience);
    Json out{{"xp", Json::array({into, need})}, {"caps", caps},
             {"ballistic", figure("ballistic", av->damageResistance, ballistic)},
             {"energy", figure("energy", av->energyResistance, energy)},
             {"rads", figure("rads", av->radExposureResistance, rads)},
             {"poison", figure("poison", av->poisonResistance, poison)},
             {"speed", figure("speed", av->speedMult, 0)}};
    out["boosted"] = boosted;
    static bool logged = false;
    if (!logged) {
        logged = true;
        spdlog::info("Stat card: own ballistic {:.0f} + worn {:.0f}, energy {:.0f} + {:.0f}, radiation {:.0f} + {:.0f}, poison {:.0f} + {:.0f}, speed {:.0f}, caps {}",
                     Value(*player, av->damageResistance), ballistic, Value(*player, av->energyResistance), energy,
                     Value(*player, av->radExposureResistance), rads, Value(*player, av->poisonResistance), poison,
                     Value(*player, av->speedMult), caps);
    }
    return out;
}
}
