#include "PluginState.h"
#include "Scope.h"
#include "Cover.h"
#include "Live.h"
#include <set>

namespace Scintilla {
namespace {
using Data = RE::TESObjectWEAP::InstanceData;
std::set<const Data*> taken;  // whose scope is held back just now; only compared, except for the weapon records
std::set<Data*> records;       // those of them that outlive a load, to be given their scope back
std::mutex guard;
}

bool Scope::Scoped(const Data& data) {
    if (data.flags.all(RE::WEAPON_FLAGS::kHasScope)) return true;
    std::scoped_lock lock{guard};
    return taken.contains(&data);
}

namespace Plugin {
namespace {
bool wanted = true, looking = false, upWas = false, scopedAim = false;
double blink = 0;  // the aim is let go for a moment, so the game raises the gun again with its scope

Data* Held(RE::PlayerCharacter& player, bool& record) {
    auto* process = player.currentProcess;
    auto* middleHigh = process ? process->middleHigh : nullptr;
    if (!middleHigh) return nullptr;
    RE::BSAutoLock lock{middleHigh->equippedItemsLock};
    for (auto& equipped : middleHigh->equippedItems) {
        auto* weapon = equipped.item.object ? equipped.item.object->As<RE::TESObjectWEAP>() : nullptr;
        if (!weapon || equipped.equipIndex.index != 0 || weapon->weaponData.type.get() != RE::WEAPON_TYPE::kGun) continue;
        auto* instance = static_cast<Data*>(equipped.item.instanceData.get());
        record = !instance;
        return instance ? instance : &weapon->weaponData;
    }
    return nullptr;
}

void Set(Data& data, bool hide, bool record) {
    std::scoped_lock lock{guard};
    if (hide && data.flags.all(RE::WEAPON_FLAGS::kHasScope)) {
        data.flags.reset(RE::WEAPON_FLAGS::kHasScope);
        taken.insert(&data);
        if (record) records.insert(&data);
    } else if (!hide && taken.erase(&data)) {
        records.erase(&data);
        data.flags.set(RE::WEAPON_FLAGS::kHasScope);
    }
}
}

void ConfigureScope(bool stayInThirdPerson) {
    wanted = stayInThirdPerson;
    spdlog::info("Scope: {}", wanted ? "stays in third person" : "as the game does it");
}

void ScopeStep(RE::PlayerCharacter& player, double dt, bool menu) {
    if (menu) { BlinkAim(false); return; }
    auto* camera = RE::PlayerCamera::GetSingleton();
    const bool third = camera && camera->currentState &&
        camera->currentState->id.get() == RE::CameraStates::k3rdPerson;
    const auto pad = Scintilla::Live::ReadPadAim();
    bool record = false;
    auto* data = Held(player, record);
    if (!pad.aim) looking = false;
    const bool up = (pad.buttons & 0x0001) != 0;
    scopedAim = wanted && third && pad.aim && data && Scope::Scoped(*data) && !looking;
    if (scopedAim && up && !upWas) {
        looking = true;
        blink = 0.25;
        spdlog::info("Scope: looking through it");
    }
    upWas = up;
    blink = std::max(0.0, blink - dt);
    BlinkAim(blink > 0.1);
    // In first person the gun has its scope, unless the view is only now changing with the aim held.
    if (data) Set(*data, wanted && third && !looking, record);
    else blink = 0;
}

bool ScopedAim() { return scopedAim; }

void ResetScope() {
    BlinkAim(false);
    looking = upWas = scopedAim = false;
    blink = 0;
    std::scoped_lock lock{guard};
    for (auto* data : records) data->flags.set(RE::WEAPON_FLAGS::kHasScope);
    records.clear();
    taken.clear();  // a load builds the weapons afresh
}
}
}
