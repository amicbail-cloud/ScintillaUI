#include "PluginState.h"
#include "Live.h"
#include "Scope.h"
#include "../../src/PadSlots.h"

namespace Scintilla::Live {
namespace {
std::atomic<bool> aimHeld{false};
struct Equipped { RE::TESObjectWEAP* weapon = nullptr; RE::TESObjectWEAP::InstanceData* instance = nullptr; };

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
    static Scintilla::Pad::Slots slots;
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
bool HasKeyword(const RE::BGSKeywordForm& form, std::initializer_list<std::string_view> names) {
    bool found = false;
    form.ForEachKeyword([&](RE::BGSKeyword* keyword) {
        const std::string_view id = keyword ? keyword->GetFormEditorID() : "";
        for (auto name : names) if (id == name) { found = true; return RE::BSContainer::ForEachResult::kStop; }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return found;
}

// Mods change a gun's role, so its instance data is read first.
const char* ReticleType(const Equipped& eq, bool scopesApart) {
    if (!eq.weapon || eq.weapon->weaponData.type.get() != RE::WEAPON_TYPE::kGun) return "melee";
    const RE::TESObjectWEAP::InstanceData& data = eq.instance ? *eq.instance : eq.weapon->weaponData;
    const auto has = [&](std::initializer_list<std::string_view> names) {
        return (data.keywords && HasKeyword(*data.keywords, names)) || HasKeyword(*eq.weapon, names);
    };
    if (has({"WeaponTypeMissileLauncher", "WeaponTypeFatman"})) return "launcher";
    if (has({"WeaponTypeHeavyGun", "WeaponTypeFlamer", "WeaponTypeMinigun"})) return "heavy";
    if (has({"WeaponTypeShotgun"})) return "shotgun";
    if (scopesApart && (Scintilla::Scope::Scoped(data) || has({"HasScope", "WeaponTypeSniper"}))) return "marksman";
    if (data.flags.all(RE::WEAPON_FLAGS::kAutomatic) || has({"WeaponTypeAutomatic"})) return "automatic";
    if (has({"WeaponTypePistol"})) return "pistol";
    return "rifle";
}
}

namespace {
std::atomic<ULONGLONG> awayUntil{0};  // lapses unless asked for again, as when the game is paused
}
void SetAimHeld(bool on) { aimHeld = on; }
void SetPadAway(bool on) { awayUntil = on ? GetTickCount64() + 250 : 0; }
PadAim ReadPadAim() { return GetTickCount64() < awayUntil.load() ? PadAim{} : ReadPadRaw(); }

PadAim ReadPadRaw() {
    // Several parts of the mod want the controller in the same frame. It is read once and the answer shared: a reading
    // is good for 4 ms, which is shorter than a frame.
    static std::mutex guard;
    static PadReading held;
    static std::chrono::steady_clock::time_point taken{};
    PadReading pad;
    {
        std::scoped_lock lock{guard};
        const auto now = std::chrono::steady_clock::now();
        if (now - taken >= std::chrono::milliseconds(4)) {
            held = ReadPad();
            taken = now;
        }
        pad = held;
    }
    // LT aims; RT fires and the right bumper swings or throws.
    return {pad.x, pad.y, pad.buttons, pad.lt > 30 || aimHeld.load(), pad.rt > 30 || (pad.buttons & 0x0200) != 0,
        pad.lx, pad.ly, pad.lt > 30};
}

namespace {
std::string_view Kind(bool scopesApart) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* process = player ? player->currentProcess : nullptr;
    auto* middleHigh = process ? process->middleHigh : nullptr;
    if (!middleHigh) return "melee";
    Equipped held;
    {
        RE::BSAutoLock lock{middleHigh->equippedItemsLock};
        for (auto& equipped : middleHigh->equippedItems) {
            auto* weapon = equipped.item.object ? equipped.item.object->As<RE::TESObjectWEAP>() : nullptr;
            if (!weapon || equipped.equipIndex.index != 0) continue;
            held = {weapon, static_cast<RE::TESObjectWEAP::InstanceData*>(equipped.item.instanceData.get())};
            break;
        }
    }
    return ReticleType(held, scopesApart);
}
}

std::string_view WeaponType() { return Kind(true); }

Scintilla::Grab::WeaponTraits HeldTraits() {
    Scintilla::Grab::WeaponTraits traits;
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* process = player ? player->currentProcess : nullptr;
    auto* middleHigh = process ? process->middleHigh : nullptr;
    if (!middleHigh) return traits;
    RE::BSAutoLock lock{middleHigh->equippedItemsLock};
    for (auto& equipped : middleHigh->equippedItems) {
        auto* weapon = equipped.item.object ? equipped.item.object->As<RE::TESObjectWEAP>() : nullptr;
        if (!weapon || equipped.equipIndex.index != 0) continue;
        const auto* instance = static_cast<RE::TESObjectWEAP::InstanceData*>(equipped.item.instanceData.get());
        const RE::TESObjectWEAP::InstanceData& data = instance ? *instance : weapon->weaponData;
        const auto has = [&](std::initializer_list<std::string_view> names) {
            return (data.keywords && HasKeyword(*data.keywords, names)) || HasKeyword(*weapon, names);
        };
        const auto type = weapon->weaponData.type.get();
        traits.gun = type == RE::WEAPON_TYPE::kGun;
        traits.pistol = has({"WeaponTypePistol"});
        traits.rifle = has({"WeaponTypeRifle", "WeaponTypeHeavyGun", "WeaponTypeShotgun"});
        traits.twoHandedMelee = type == RE::WEAPON_TYPE::kTwoHandSword || type == RE::WEAPON_TYPE::kTwoHandAxe ||
            has({"WeaponTypeMelee2H"});
        break;
    }
    return traits;
}
bool HeldThrowsSlowly() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* process = player ? player->currentProcess : nullptr;
    auto* middleHigh = process ? process->middleHigh : nullptr;
    if (!middleHigh) return false;
    RE::BSAutoLock lock{middleHigh->equippedItemsLock};
    for (auto& equipped : middleHigh->equippedItems) {
        auto* weapon = equipped.item.object ? equipped.item.object->As<RE::TESObjectWEAP>() : nullptr;
        if (!weapon || equipped.equipIndex.index != 0) continue;
        const auto* instance = static_cast<RE::TESObjectWEAP::InstanceData*>(equipped.item.instanceData.get());
        const RE::TESObjectWEAP::InstanceData& data = instance ? *instance : weapon->weaponData;
        const auto has = [&](std::initializer_list<std::string_view> names) {
            return (data.keywords && HasKeyword(*data.keywords, names)) || HasKeyword(*weapon, names);
        };
        return has({"WeaponTypePlasma", "WeaponTypeMissileLauncher", "WeaponTypeFatman"});
    }
    return false;
}
std::string_view WeaponClass() { return Kind(false); }

NativeHudSnapshot LatestNativeHud() {
    const auto* ui = RE::UI::GetSingleton();
    return {!ui || !ui->GetMenuOpen(RE::BSFixedString("HUDMenu"))};
}
}
