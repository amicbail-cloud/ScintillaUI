#include "PluginState.h"
#include "Select.h"
#include "LockOn.h"
#include "Movement.h"
#include "SelectCore.h"
#include <REL/Trampoline.h>

// The game casts a ray from the crosshair and asks what reference it hit. In third person that answer is replaced
// with the nearest sensible thing by the character, unless the crosshair is already on something usable.
// Where to hook, and the check that the calls are what we expect, follow Fusion Framework's CrosshairPick
// (github.com/wushen233/fusion-framework-fo4, GPL-3.0).
namespace Scintilla::Plugin {
namespace {
using namespace Scintilla::Select;

constexpr std::uint64_t kUpdatePickRef = 2219554, kFindReferenceFor3D = 2201082;
constexpr std::ptrdiff_t kActivateCall = 0xA9F, kSightCall = 0x1995;  // the two calls inside ViewCaster::UpdatePickRef
constexpr double kLookSeconds = 0.1;

bool wanted = true, installed = false;
double wait = 0;
RE::ObjectRefHandle offered;  // what to answer with; empty for none
RE::ObjectRefHandle shown;    // what the last answer was, which is what the prompt names
std::uint32_t offeredID = 0;
bool active = false, overrode = false;
unsigned reports = 0;

using Find = RE::TESObjectREFR* (*)(RE::NiAVObject*);
Find activateOriginal = nullptr, sightOriginal = nullptr;

// Whether pressing the button on it would do anything, and how readily it should be offered.
std::optional<double> Usable(RE::PlayerCharacter& player, RE::TESObjectREFR& ref) {
    if (&ref == &player || ref.IsDisabled() || ref.IsDeleted() || !ref.Get3D()) return std::nullopt;
    const auto* base = ref.GetObjectReference();
    if (!base) return std::nullopt;
    const char* name = ref.GetDisplayFullName();
    if (!name || !*name) return std::nullopt;
    using Form = RE::ENUM_FORM_ID;
    switch (base->GetFormType()) {
        case Form::kMISC: case Form::kWEAP: case Form::kARMO: case Form::kALCH: case Form::kAMMO:
        case Form::kBOOK: case Form::kKEYM: case Form::kNOTE: return 0.0;
        case Form::kCONT: case Form::kTERM: case Form::kDOOR: return 0.1;
        case Form::kFLOR: case Form::kACTI: return 0.2;
        case Form::kFURN: return 0.5;
        case Form::kNPC_: {
            auto* actor = ref.As<RE::Actor>();
            if (!actor) return std::nullopt;
            if (actor->IsDead(false)) return 0.1;
            return actor->GetHostileToActor(&player) ? std::nullopt : std::optional<double>(0.2);
        }
        default: return std::nullopt;
    }
}

bool InReach(RE::PlayerCharacter& player, const RE::TESObjectREFR& ref) {
    const auto& a = player.data.location;
    const auto& b = ref.data.location;
    return std::hypot(a.x - b.x, a.y - b.y) <= kReach && std::abs(a.z + 60.0F - b.z) <= kReach;
}

void Note(RE::PlayerCharacter& player, RE::TESObjectREFR* ref) {
    shown = ref && Usable(player, *ref) && InReach(player, *ref) ? RE::ObjectRefHandle{ref->GetHandle()}
                                                                : RE::ObjectRefHandle{};
}

RE::TESObjectREFR* Activate(RE::NiAVObject* object) {
    auto* found = activateOriginal(object);
    overrode = false;
    if (!active) return found;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return found;
    // The crosshair on something usable within reach always wins.
    if (found && Usable(*player, *found) && InReach(*player, *found)) { Note(*player, found); return found; }
    const auto ref = offered.get();
    if (!ref || !Usable(*player, *ref)) { Note(*player, found); return found; }
    Note(*player, ref.get());
    overrode = true;
    return ref.get();
}

// The second cast checks nothing stands in the way. Ours was checked when it was chosen.
RE::TESObjectREFR* Sight(RE::NiAVObject* object) {
    auto* found = sightOriginal(object);
    if (!active || !overrode) return found;
    const auto ref = offered.get();
    return ref ? ref.get() : found;
}

// A call to `target`, or one another mod has already sent to its own code, which the hook then chains.
bool CallsOrChains(std::uintptr_t site, std::uintptr_t target) {
    if (*reinterpret_cast<const std::uint8_t*>(site) != 0xE8) return false;
    std::int32_t displacement{};
    std::memcpy(&displacement, reinterpret_cast<const void*>(site + 1), sizeof(displacement));
    const auto callee = site + 5 + displacement;
    if (callee == target) return true;
    MEMORY_BASIC_INFORMATION game{}, memory{};
    return VirtualQuery(reinterpret_cast<const void*>(site), &game, sizeof(game)) &&
        VirtualQuery(reinterpret_cast<const void*>(callee), &memory, sizeof(memory)) && memory.State == MEM_COMMIT &&
        memory.AllocationBase != game.AllocationBase;
}

bool Busy() {
    const auto* ui = RE::UI::GetSingleton();
    return !ui || ui->GetMenuOpen(RE::BSFixedString("WorkshopMenu")) || ui->GetMenuOpen(RE::BSFixedString("VATSMenu")) ||
        ui->GetMenuOpen(RE::BSFixedString("DialogueMenu"));
}

}

void ConfigureSelect(bool enabled) {
    wanted = enabled;
    spdlog::info("Select: {}", wanted ? "on" : "off");
}

void InstallSelect() {
    static bool tried = false;
    if (tried) return;
    tried = true;
    const auto update = REL::Relocation<std::uintptr_t>{ REL::ID(kUpdatePickRef) }.address();
    const auto find = REL::Relocation<std::uintptr_t>{ REL::ID(kFindReferenceFor3D) }.address();
    const auto activate = update + kActivateCall, sight = update + kSightCall;
    if (!CallsOrChains(activate, find) || !CallsOrChains(sight, find)) {
        spdlog::error("Select: the game's code is not as expected, left alone");
        return;
    }
    static REL::Trampoline trampoline{ "ScintillaUI_Select" };
    trampoline.create(64, reinterpret_cast<void*>(activate));
    activateOriginal = sightOriginal = reinterpret_cast<Find>(find);
    activateOriginal = reinterpret_cast<Find>(trampoline.write_call<5>(activate, &Activate));
    sightOriginal = reinterpret_cast<Find>(trampoline.write_call<5>(sight, &Sight));
    installed = true;
    spdlog::info("Select: ready");
}

void SelectStep(RE::PlayerCharacter& player, float delta, bool menu) {
    if (!installed) return;
    auto* camera = RE::PlayerCamera::GetSingleton();
    const auto* view = RE::Main::WorldRootCamera();
    // Not while aiming or fighting with the weapon up: the crosshair is being used for that.
    active = wanted && !menu && camera && view && camera->currentState &&
        camera->currentState->id.get() == RE::CameraStates::k3rdPerson && !FacingForAction() && !Busy() &&
        player.lifeState == 0 && !RE::PowerArmor::ActorInPowerArmor(player);
    if (!active) { offered = {}; offeredID = 0; shown = {}; return; }
    if ((wait -= delta) > 0) return;
    wait = kLookSeconds;

    const double x = view->worldToCam[0][0], y = view->worldToCam[0][1];
    if (!(std::hypot(x, y) > 1e-5)) return;
    const double heading = std::atan2(-y, x);
    const auto& at = player.data.location;
    const RE::NiPoint3 head{at.x, at.y, at.z + 105.0F};

    std::vector<Candidate> found;
    std::vector<RE::TESObjectREFR*> refs;
    auto* world = RE::TES::GetSingleton();
    if (!world) return;
    world->ForEachReferenceInRange(at, static_cast<float>(kReach * 1.5), [&](RE::TESObjectREFR* ref) {
        if (!ref || !InReach(player, *ref)) return RE::BSContainer::ForEachResult::kContinue;
        const auto penalty = Usable(player, *ref);
        if (!penalty) return RE::BSContainer::ForEachResult::kContinue;
        const auto& p = ref->data.location;
        const double dx = p.x - at.x, dy = p.y - at.y, flat = std::hypot(dx, dy);
        const double off = flat < 1.0 ? 0.0 : std::abs(std::remainder(std::atan2(dx, dy) - heading, 2.0 * std::numbers::pi));
        found.push_back({ref->GetFormID(), off, flat, *penalty});
        refs.push_back(ref);
        return RE::BSContainer::ForEachResult::kContinue;
    });

    // Best first; the first one that can be seen is the one offered.
    std::uint32_t chosen = 0;
    while (!found.empty()) {
        const auto id = Pick(found, offeredID);
        if (!id) break;
        std::size_t i = 0;
        while (i < found.size() && found[i].id != id) ++i;
        auto* ref = refs[i];
        const auto& centre = ref->Get3D()->worldBound.center;
        if (CanSee(player, *ref, head, centre)) {
            chosen = id;
            if (id != offeredID) {
                offered = RE::ObjectRefHandle{ref->GetHandle()};
                if (reports < 40) {
                    ++reports;
                    spdlog::info("Select: offering {:08X} '{}'", id, ref->GetDisplayFullName());
                }
            }
            break;
        }
        found.erase(found.begin() + static_cast<std::ptrdiff_t>(i));
        refs.erase(refs.begin() + static_cast<std::ptrdiff_t>(i));
    }
    if (!chosen) offered = {};
    offeredID = chosen;
}

std::optional<RE::NiPoint3> SelectedPoint(RE::PlayerCharacter& player) {
    const auto ref = shown.get();
    if (!active || !ref || !ref->Get3D() || !InReach(player, *ref)) return std::nullopt;
    return ref->Get3D()->worldBound.center;
}

void ResetSelect() {
    shown = {};
    offered = {};
    offeredID = 0;
    active = overrode = false;
    reports = 0;
}
}
