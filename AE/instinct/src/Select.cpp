#include "PluginState.h"
#include "Grab.h"
#include "EnemyCard.h"
#include "Select.h"
#include "LockOn.h"
#include "Movement.h"
#include "SelectCore.h"
#include "GrabCore.h"
#include "HeadCore.h"
#include "Mods.h"
#include "Live.h"
#include "FloatName.h"
#include "Damage.h"
#include "Spot.h"
#include "Pose.h"
#include "../../src/DamageCore.h"
#include <REL/Trampoline.h>
#include <array>
#include <fstream>

// The game casts a ray from the crosshair and asks what reference it hit. In third person that answer is replaced
// with the nearest sensible thing by the character, unless the crosshair is already on something usable.
// Where to hook, and the check that the calls are what we expect, follow Fusion Framework's CrosshairPick
// (github.com/wushen233/fusion-framework-fo4, GPL-3.0).
namespace Scintilla::Plugin {
double Flat(const RE::NiPoint3& a, const RE::NiPoint3& b);
namespace {
using namespace Scintilla::Select;

constexpr std::uint64_t kUpdatePickRef = 2219554, kFindReferenceFor3D = 2201082;
constexpr std::ptrdiff_t kActivateCall = 0xA9F, kSightCall = 0x1995;  // the two calls inside ViewCaster::UpdatePickRef
constexpr double kLookSeconds = 0.1;

SelectOptions picking;
double handReach = 0;        // see SetSelectReach
RE::ObjectRefHandle prompted;  // the last answer given to the game
bool installed = false;
double wait = 0;
RE::ObjectRefHandle offered;  // what to answer with; empty for none
RE::ObjectRefHandle shown;    // what the last answer was, which is what the prompt names
std::uint32_t offeredID = 0;
RE::ObjectRefHandle named;    // what the prompt named at the last step, to see it being picked up
std::uint32_t namedID = 0;
Gather gather;
bool active = false, overrode = false;
bool watching = false;  // what the prompt names is noted, whether or not the pick is being changed

std::uint32_t pinned = 0;  // a choice stepped to with the button
RE::ObjectRefHandle crosshair;  // what the game's own ray last landed on, if it can be used and is in reach
unsigned calls = 0, callsSeen = 0;  // how often the game has asked, to tell when the above is stale
unsigned wasButtons = 0;
std::map<std::string, std::int32_t> borrowed;  // favourite keys taken off the next-item button for now

Scintilla::Head::Glance glance;
RE::ObjectRefHandle interesting, talker;
double interestWait = 0, talkerWait = 0, talking = 0, interestStep = 0;
unsigned talkReports = 0, glanceReports = 0;
unsigned reports = 0;

struct Mark {
    RE::ObjectRefHandle ref;
    std::uint32_t id = 0;
    Sighting sight;
    std::uint64_t checked = 0;  // when its line of sight was last looked along; 0 for never
    double distance = 0;
};
std::vector<Mark> marks;
double markWait = 0;
std::uint64_t markTurn = 0;
std::string marksSent;       // the last thing sent to the page, so an unchanged picture is not sent again
bool marksShowing = false;
constexpr int kSightsAFrame = 4;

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
    constexpr auto kind = [](int rank) { return rank / 23.0 * 0.1; };  // the order of preference by kind
    switch (base->GetFormType()) {
        case Form::kKEYM: return kind(1);
        case Form::kNOTE: return kind(2);
        case Form::kAMMO: return kind(5);
        case Form::kALCH: return kind(7);
        case Form::kWEAP: return kind(8);
        case Form::kARMO: return kind(9);
        case Form::kBOOK: return kind(12);
        case Form::kACTI: case Form::kTERM: return kind(13);
        case Form::kFLOR: return kind(14);
        case Form::kMISC: return kind(18);
        case Form::kCONT: return kind(19);
        case Form::kFURN: return kind(20);
        case Form::kDOOR: return kind(21);
        case Form::kNPC_: {
            auto* actor = ref.As<RE::Actor>();
            if (!actor) return std::nullopt;
            if (actor->IsDead(false)) return kind(17);
            return actor->GetHostileToActor(&player) ? std::nullopt : std::optional<double>(kind(17));
        }
        default: return std::nullopt;
    }
}

bool InReach(RE::PlayerCharacter& player, RE::TESObjectREFR& ref);
std::optional<bool> HandGets(RE::PlayerCharacter& player, RE::TESObjectREFR& ref, double reach, bool offered);
std::vector<HudPoint> Corners(RE::TESObjectREFR& ref);

bool Body(RE::TESObjectREFR& ref) {
    auto* actor = ref.As<RE::Actor>();
    return actor && actor->IsDead(false);
}

// Where a thing is. A body can slide or fly a long way from where its owner fell, so it is found by its hips.
RE::NiPoint3 Where(RE::TESObjectREFR& ref) {
    if (auto* model = ref.Get3D()) {
        if (!Body(ref)) return model->worldBound.center;
        static const RE::BSFixedString hips{"COM"};
        if (const auto* node = model->GetObjectByName(hips)) return node->world.translate;
    }
    return ref.data.location;
}

// The points a thing is aimed at and looked for by: a body by its limbs, anything else by its middle and a little
// above, so that one edge in the way does not hide it.
struct Spots {
    std::array<RE::NiPoint3, 6> at{};
    std::size_t count = 0;
    void Add(RE::NiPoint3 p, float up = 0.0F) {
        p.z += up;
        if (count < at.size()) at[count++] = p;
    }
};

Spots SpotsOf(RE::TESObjectREFR& ref) {
    Spots out;
    auto* model = ref.Get3D();
    if (model && Body(ref)) {
        static const RE::BSFixedString parts[]{"COM", "HEAD", "LLeg_Foot", "RLeg_Foot", "LArm_Hand", "RArm_Hand"};
        for (const auto& part : parts)
            if (const auto* node = model->GetObjectByName(part)) out.Add(node->world.translate, 8.0F);
    }
    if (!out.count) {
        if (model) {
            const auto& bound = model->worldBound;
            out.Add(bound.center);
            out.Add(bound.center, std::min(static_cast<float>(bound.fRadius) * 0.6F, 30.0F));
        } else
            out.Add(ref.data.location);
    }
    return out;
}

// From the middle of the character to the nearest part.
double Nearest(const RE::PlayerCharacter& player, const Spots& spots) {
    const auto& a = player.data.location;
    double best = 1e9;
    for (std::size_t i = 0; i < spots.count; ++i)
        best = std::min(best, static_cast<double>(std::hypot(spots.at[i].x - a.x, spots.at[i].y - a.y,
            spots.at[i].z - (a.z + 60.0F))));
    return best;
}

// Several lines from across the character, at chest, head and above, so a corner or a table edge does not hide a
// thing that can plainly be reached.
bool InSight(RE::PlayerCharacter& player, RE::TESObjectREFR& ref) {
    const auto spots = SpotsOf(ref);
    const auto& at = player.data.location;
    const float dx = spots.at[0].x - at.x, dy = spots.at[0].y - at.y, flat = std::hypot(dx, dy);
    const float sideX = flat > 1.0F ? dy / flat : 1.0F, sideY = flat > 1.0F ? -dx / flat : 0.0F;
    constexpr float kAcross[]{0.0F, -30.0F, 30.0F}, kUp[]{110.0F, 145.0F, 65.0F};
    for (std::size_t i = 0; i < 9; ++i) {
        const RE::NiPoint3 from{at.x + sideX * kAcross[i / 3], at.y + sideY * kAcross[i / 3], at.z + kUp[i % 3]};
        if (CanSee(player, ref, from, spots.at[i % spots.count])) return true;
    }
    return false;
}

// The middle of the screen: where the camera is and the way it looks.
struct Aim { RE::NiPoint3 eye; double x, y, z; };

std::optional<Aim> ReadAim(const RE::NiCamera& view) {
    const auto& m = view.worldToCam;
    const double length = std::hypot(m[3][0], m[3][1], m[3][2]);
    if (!(length > 1e-5)) return std::nullopt;
    return Aim{view.world.translate, m[3][0] / length, m[3][1] / length, m[3][2] / length};
}

double Angle(const Aim& aim, const Spots& spots) {
    double best = std::numbers::pi;
    for (std::size_t i = 0; i < spots.count; ++i) {
        const double dx = spots.at[i].x - aim.eye.x, dy = spots.at[i].y - aim.eye.y, dz = spots.at[i].z - aim.eye.z;
        const double length = std::hypot(dx, dy, dz);
        if (length < 1.0) return 0.0;
        best = std::min(best, std::acos(std::clamp((dx * aim.x + dy * aim.y + dz * aim.z) / length, -1.0, 1.0)));
    }
    return best;
}

double Price(RE::TESObjectREFR& ref) {
    auto* form = RE::fallout_cast<RE::TESValueForm*>(ref.GetObjectReference());
    return form ? static_cast<double>(form->GetFormValue()) : 0.0;
}

// The game only asks what is under the crosshair when its ray lands on something, and from a standing character the
// ray often passes over a thing on the floor into the open. While there is something to offer, the ray is made long
// enough to reach a floor or a wall, and put back as soon as there is not.
constexpr float kStretch = 8000.0F;
struct Ray { RE::Setting* setting = nullptr; float number = 0; std::int32_t whole = 0; };
std::vector<Ray> rays;
bool raysSought = false, stretched = false;

// A list the library points at is only used if it is what it says it is.
bool Genuine(const void* object, std::uintptr_t table) {
    MEMORY_BASIC_INFORMATION memory{};
    return object && VirtualQuery(object, &memory, sizeof(memory)) && memory.State == MEM_COMMIT &&
        !(memory.Protect & (PAGE_NOACCESS | PAGE_GUARD)) && *static_cast<const std::uintptr_t*>(object) == table;
}

void FindRays() {
    raysSought = true;
    const auto note = [](const char* list, RE::Setting* setting) {
        if (!setting) return;
        const auto type = setting->GetType();
        if (type != RE::Setting::SETTING_TYPE::kFloat && type != RE::Setting::SETTING_TYPE::kInt) return;
        rays.push_back({setting});
        spdlog::info("Select: {} {} is {:.0f}", list, setting->GetKey(),
            type == RE::Setting::SETTING_TYPE::kFloat ? setting->GetFloat() : static_cast<float>(setting->GetInt()));
    };
    auto* prefs = RE::INIPrefSettingCollection::GetSingleton();
    auto* ini = RE::INISettingCollection::GetSingleton();
    const bool prefsOk = Genuine(prefs, REL::Relocation<std::uintptr_t>{RE::VTABLE::INIPrefSettingCollection[0]}.address());
    const bool iniOk = Genuine(ini, REL::Relocation<std::uintptr_t>{RE::VTABLE::INISettingCollection[0]}.address());
    for (const char* name : {"fActivatePickLength:Interface", "iActivatePickLength:Interface"}) {
        if (prefsOk) note("prefs", prefs->GetSetting(name));
        if (iniOk) note("ini", ini->GetSetting(name));
    }
    if (auto* game = RE::GameSettingCollection::GetSingleton())
        for (const char* name : {"fActivatePickLength", "iActivatePickLength"}) note("game", game->GetSetting(name));
    if (rays.empty()) spdlog::warn("Select: the game's crosshair reach was not found (lists ok: {} {})", prefsOk, iniOk);
}

void Stretch(bool on) {
    if (on == stretched) return;
    if (on && !raysSought) FindRays();
    for (auto& ray : rays) {
        if (ray.setting->GetType() == RE::Setting::SETTING_TYPE::kFloat) {
            if (on) {
                ray.number = ray.setting->GetFloat();
                ray.setting->SetFloat(std::max(ray.number, kStretch));
            } else
                ray.setting->SetFloat(ray.number);
        } else if (on) {
            ray.whole = ray.setting->GetInt();
            ray.setting->SetInt(std::max(ray.whole, static_cast<std::int32_t>(kStretch)));
        } else
            ray.setting->SetInt(ray.whole);
    }
    stretched = on && !rays.empty();
}

// Whether it is something a loot list would show.
bool Listed(const RE::TESBoundObject& object) {
    using Form = RE::ENUM_FORM_ID;
    if (object.GetFormType() == Form::kARMO) return !(object.GetFormFlags() & 0x4);  // skins and the like
    if (object.GetFormType() == Form::kWEAP) {
        const auto& weapon = static_cast<const RE::TESObjectWEAP&>(object);
        return !weapon.weaponData.flags.all(RE::WEAPON_FLAGS::kNotPlayable);
    }
    return true;
}

// The point looked for to know nothing stands in the way. A body's is lifted clear of the ground it lies on.
RE::NiPoint3 Sighted(RE::TESObjectREFR& ref) {
    if (!Body(ref)) return ref.Get3D()->worldBound.center;
    auto at = Where(ref);
    at.z += 15.0F;
    return at;
}

// False only when the game has its contents and there is nothing to take.
bool Holds(RE::TESObjectREFR& ref) {
    auto* list = ref.inventoryList;
    if (!list) return true;
    RE::BSAutoReadLock lock{list->rwLock};
    for (const auto& entry : list->data)
        if (entry.object && entry.GetCount() > 0 && Listed(*entry.object)) return true;
    return false;
}

// Furniture to sit or lie on. Workbenches and power armour are kept.
bool Seat(RE::TESFurniture& furniture, RE::TESObjectREFR& ref) {
    if (furniture.wbData.type.get() != RE::WorkbenchData::Type::kNone) return false;
    bool armour = false;
    furniture.ForEachKeyword([&](RE::BGSKeyword* keyword) {
        if (keyword && std::string_view(keyword->formEditorID.c_str()).find("PowerArmor") != std::string_view::npos)
            armour = true;
        return armour ? RE::BSContainer::ForEachResult::kStop : RE::BSContainer::ForEachResult::kContinue;
    });
    return !armour && !(ref.inventoryList && Holds(ref));
}

// Whether the menu has its kind switched on.
bool Wanted(RE::TESObjectREFR& ref, const RE::TESBoundObject& base) {
    using Form = RE::ENUM_FORM_ID;
    switch (base.GetFormType()) {
        case Form::kKEYM: case Form::kNOTE: case Form::kAMMO: case Form::kALCH: case Form::kWEAP: case Form::kARMO:
        case Form::kBOOK: case Form::kMISC: case Form::kFLOR: return picking.items;
        case Form::kCONT: return picking.containers;
        case Form::kNPC_: return Body(ref) ? picking.bodies : picking.people;
        case Form::kDOOR: return picking.doors;
        case Form::kFURN: return picking.furniture;
        default: return true;  // switches, terminals and the like are always offered
    }
}

// Whether to offer it unasked. Looking straight at it always works, whatever this says.
bool Worth(RE::TESObjectREFR& ref) {
    auto* base = ref.GetObjectReference();
    if (!base || !Wanted(ref, *base)) return false;
    using Form = RE::ENUM_FORM_ID;
    switch (base->GetFormType()) {
        case Form::kCONT: return !picking.skipEmpty || Holds(ref);
        case Form::kNPC_: {
            auto* actor = ref.As<RE::Actor>();
            return !picking.skipEmpty || !actor || !actor->IsDead(false) || Holds(ref);
        }
        case Form::kFURN: return !picking.skipClutter || !Seat(*static_cast<RE::TESFurniture*>(base), ref);
        case Form::kMISC: {
            auto* misc = static_cast<RE::TESObjectMISC*>(base);
            return !picking.skipClutter || misc->GetFormValue() > 0 || (misc->componentData && !misc->componentData->empty());
        }
        default: return true;
    }
}

// The next-item button is usually a favourite's. While there is more than one thing to step between it is taken off
// the favourite, and given back afterwards. Only what was taken is given back.
void Borrow(unsigned key, bool take, unsigned held) {
    if (!take && borrowed.empty()) return;
    if (!take && (held & key)) return;  // not while it is still down
    auto* controls = RE::ControlMap::GetSingleton();
    if (!controls) return;
    auto* context = controls->controlMaps[std::to_underlying(RE::UserEvents::INPUT_CONTEXT_ID::kMainGameplay)];
    if (!context) return;
    for (auto& mapping : context->deviceMappings[std::to_underlying(RE::INPUT_DEVICE::kGamepad)]) {
        const std::string name = mapping.eventID.c_str();
        if (_strnicmp(name.c_str(), "Quickkey", 8) != 0 && _strnicmp(name.c_str(), "Favorite", 8) != 0) continue;
        if (take && mapping.inputKey == static_cast<std::int32_t>(key)) {
            borrowed[name] = mapping.inputKey;
            mapping.inputKey = RE::ControlMap::kInvalid;
        } else if (!take && mapping.inputKey == static_cast<std::int32_t>(RE::ControlMap::kInvalid)) {
            if (const auto it = borrowed.find(name); it != borrowed.end()) mapping.inputKey = it->second;
        }
    }
    if (!take) borrowed.clear();
}

// Where the named thing is on screen, for the game's own prompt to be moved there. ScintillaUI does this itself.
void Label(RE::PlayerCharacter& player, const RE::NiCamera* view) {
    std::optional<std::array<double, 2>> at;
    static const bool other = GetModuleHandleW(L"ScintillaUI.dll") != nullptr;
    if (other) return;
    const auto ref = shown.get();
    if (picking.floatName && watching && view && ref && ref->Get3D() && InReach(player, *ref)) {
        auto* base = ref->GetObjectReference();
        auto* actor = ref->As<RE::Actor>();
        // A container or a body brings up the loot list, which stays where it is.
        const bool loots = (base && base->GetFormType() == RE::ENUM_FORM_ID::kCONT) || (actor && actor->IsDead(false));
        const auto& bound = ref->Get3D()->worldBound;
        const double above = bound.center.z + std::min(static_cast<double>(bound.fRadius), 40.0) + 4.0;
        if (!loots)
            if (const auto p = Scintilla::Damage::Project(view->worldToCam, bound.center.x, bound.center.y, above))
                at = std::array<double, 2>{std::clamp(p->x, 0.12, 0.88), std::clamp(p->y, 0.2, 0.85)};
    }
    FloatName(at);
}

// Whether ScintillaUI's own button has put the HUD away.
bool HudPutAway() {
    const auto module = GetModuleHandleW(L"ScintillaUI.dll");
    if (!module) return false;
    static const auto hidden = reinterpret_cast<bool (*)()>(GetProcAddress(module, "ScintillaHudHidden"));
    return hidden && hidden();
}

// Things get a circle; living people do not, and neither does a plant already picked.
bool Markable(RE::PlayerCharacter& player, RE::TESObjectREFR& ref) {
    if (!Usable(player, ref) || !Worth(ref)) return false;
    if (auto* actor = ref.As<RE::Actor>()) return actor->IsDead(false);
    const auto* base = ref.GetObjectReference();
    constexpr std::uint32_t kPicked = 1 << 13;
    return !(base->GetFormType() == RE::ENUM_FORM_ID::kFLOR && (ref.GetFormFlags() & kPicked));
}

// Which things are close enough to be marked. What was already known about each is kept.
void GatherMarks(RE::PlayerCharacter& player) {
    auto* world = RE::TES::GetSingleton();
    if (!world) return;
    const auto& at = player.data.location;
    std::vector<Mark> next;
    world->ForEachReferenceInRange(at, static_cast<float>(kMarkRange), [&](RE::TESObjectREFR* ref) {
        if (!ref || !Markable(player, *ref)) return RE::BSContainer::ForEachResult::kContinue;
        const auto p = Where(*ref);
        const double distance = std::hypot(p.x - at.x, p.y - at.y, p.z - (at.z + 40.0F));
        if (distance >= kMarkRange) return RE::BSContainer::ForEachResult::kContinue;
        Mark mark{RE::ObjectRefHandle{ref->GetHandle()}, ref->GetFormID()};
        mark.distance = distance;
        for (const auto& old : marks)
            if (old.id == mark.id) { mark.sight = old.sight; mark.checked = old.checked; break; }
        next.push_back(std::move(mark));
        return RE::BSContainer::ForEachResult::kContinue;
    });
    std::sort(next.begin(), next.end(), [](const Mark& a, const Mark& b) { return a.distance < b.distance; });
    if (next.size() > kMarkMost) next.resize(kMarkMost);
    marks = std::move(next);
}

// Once a frame while the circles are wanted: looks along a few lines of sight, the longest unlooked-at first, and
// sends the page where each circle goes.
void MarkStep(RE::PlayerCharacter& player, float delta, const RE::NiCamera& view) {
    const auto aimed = shown.get();
    const std::uint32_t aimedID = aimed ? aimed->GetFormID() : 0;
    const double reach = handReach > 0 ? handReach : Grab::kPickFlat;
    if (!picking.circles) {
        marks.clear();
        // Whatever the prompt names may be marked, skipped kind or not; a person on their feet is not taken.
        auto* person = aimed ? aimed->As<RE::Actor>() : nullptr;
        if (picking.reachMark && aimed && (!person || person->IsDead(false)) && Usable(player, *aimed))
            marks.push_back({RE::ObjectRefHandle{aimed->GetHandle()}, aimedID});
    } else if ((markWait -= delta) <= 0) {
        markWait = 0.3;
        GatherMarks(player);
    }

    struct Placed { Mark* mark; RE::TESObjectREFR* ref; Scintilla::Damage::Screen at; RE::NiPoint3 point; };
    std::vector<Placed> placed;
    for (auto& mark : marks) {
        const auto ref = mark.ref.get();
        if (!ref || ref->IsDisabled() || ref->IsDeleted() || !ref->Get3D()) continue;
        const auto point = Sighted(*ref);
        if (const auto at = Scintilla::Damage::Project(view.worldToCam, point.x, point.y, point.z))
            placed.push_back({&mark, ref.get(), *at, point});
    }

    std::vector<Placed*> stale;
    for (auto& item : placed) stale.push_back(&item);
    std::stable_sort(stale.begin(), stale.end(),
        [](const Placed* a, const Placed* b) { return a->mark->checked < b->mark->checked; });
    const RE::NiPoint3 eye = view.world.translate;
    for (std::size_t i = 0; i < stale.size() && i < kSightsAFrame; ++i) {
        stale[i]->mark->checked = ++markTurn;
        stale[i]->mark->sight.Checked(CanSee(player, *stale[i]->ref, eye, stale[i]->point));
    }

    const auto& from = player.data.location;
    std::vector<HudMark> drawn;
    std::string list;
    const bool page = GameMarksFailed();
    for (const auto& item : placed) {
        const bool filled = item.mark->id == aimedID;  // what the prompt names
        if (!filled && !item.mark->sight.shown) continue;
        const auto p = Where(*item.ref);
        const double distance = std::hypot(p.x - from.x, p.y - from.y, p.z - (from.z + 40.0F));
        double solid = MarkOpacity(distance);
        const bool gets = picking.reachMark && distance <= kReach * 1.5 &&
            HandGets(player, *item.ref, reach, filled).value_or(false);
        if (gets) solid = std::max(solid, 0.85);
        if (!picking.circles && !gets) continue;  // without circles the mark only says "you can take this"
        if (solid <= 0.01) continue;
        drawn.push_back({item.point.x, item.point.y, item.point.z, static_cast<float>(solid), filled, gets});
        if (page)
            list += std::format("{}[{},{:.4f},{:.4f},{:.2f},{},{}]", list.empty() ? "" : ",", item.mark->id, item.at.x,
                item.at.y, solid, filled ? 1 : 0, gets ? 1 : 0);
    }
    std::vector<HudPoint> frame;
    if (picking.frame && !page && aimed && aimed->Get3D() && Usable(player, *aimed) && InReach(player, *aimed))
        frame = Corners(*aimed);
    if (drawn.empty() && frame.empty()) { ClearCircles(); return; }
    if (!page) {
        GameMarks(std::move(drawn), picking.circleSize, std::move(frame));
        marksShowing = true;
        return;
    }
    if (!domReady || !ViewValid()) return;
    const auto message = std::format("{{\"s\":{:.2f},\"m\":[{}]}}", picking.circleSize, list);
    api->Show(g_view);
    if (marksShowing && message == marksSent) return;
    api->InteropCall(g_view, "hudMarks", message.c_str());
    marksSent = message;
    marksShowing = true;
}

bool InReach(RE::PlayerCharacter& player, RE::TESObjectREFR& ref) {
    return Nearest(player, SpotsOf(ref)) <= kReach;
}

// Whether the hand gets to a thing it would take from: a loose one, or a container or body. Nothing for the rest.
std::optional<bool> HandGets(RE::PlayerCharacter& player, RE::TESObjectREFR& ref, double reach, bool offered) {
    const auto* base = ref.GetObjectReference();
    if (!base) return std::nullopt;
    using Form = RE::ENUM_FORM_ID;
    auto* actor = ref.As<RE::Actor>();
    if (base->GetFormType() == Form::kCONT || (actor && actor->IsDead(false)))
        return HandCanReach(player, ref, reach / Grab::kPickFlat, offered);
    switch (base->GetFormType()) {
        case Form::kKEYM: case Form::kNOTE: case Form::kAMMO: case Form::kALCH: case Form::kWEAP: case Form::kARMO:
        case Form::kBOOK: case Form::kMISC:
        {
            // Floor things ask him closer than shelves do. Told by the model's middle, as the pickup itself is.
            const auto* model = ref.Get3D();
            const double height = (model ? model->worldBound.center.z : ref.data.location.z) - player.data.location.z;
            return Flat(player.data.location, ref.data.location) <= reach * Grab::PickReach(height, 1.0) / Grab::kPickFlat;
        }
        default:
            return std::nullopt;
    }
}

// A thing too far off for the hand to get to: a loose one, or a container or body and its loot list.
bool TooFar(RE::PlayerCharacter& player, RE::TESObjectREFR& ref) {
    if (!(handReach > 0)) return false;
    // Only where a hand is going to do the taking: in first person and in power armor things are picked up as ever.
    const auto* camera = RE::PlayerCamera::GetSingleton();
    if (!camera || !camera->currentState || camera->currentState->id.get() != RE::CameraStates::k3rdPerson ||
        RE::PowerArmor::ActorInPowerArmor(player))
        return false;
    const auto gets = HandGets(player, ref, handReach, prompted.get().get() == &ref);
    return gets && !*gets;
}

// The corners of the chosen thing, for the outline to be drawn round. A body lies as it fell, so it is taken limb by
// limb; everything else by the box of what it is, turned and sized as it stands. People on their feet get none.
std::vector<HudPoint> Corners(RE::TESObjectREFR& ref) {
    std::vector<HudPoint> out;
    auto* model = ref.Get3D();
    const auto* base = ref.GetObjectReference();
    if (!model || !base) return out;
    const auto cube = [&](const RE::NiPoint3& at, float half) {
        for (int i = 0; i < 8; ++i)
            out.push_back({at.x + (i & 1 ? half : -half), at.y + (i & 2 ? half : -half), at.z + (i & 4 ? half : -half)});
    };
    if (auto* actor = ref.As<RE::Actor>()) {
        if (!actor->IsDead(false)) return out;
        static const RE::BSFixedString parts[]{"COM", "SPINE2", "HEAD", "LLeg_Foot", "RLeg_Foot", "LArm_Hand", "RArm_Hand"};
        for (const auto& part : parts)
            if (const auto* node = model->GetObjectByName(part)) cube(node->world.translate, 9.0F);
        return out;
    }
    const auto& low = base->boundData.boundMin;
    const auto& high = base->boundData.boundMax;
    if (high.x <= low.x && high.y <= low.y && high.z <= low.z) {  // nothing said of its size
        cube(model->worldBound.center, std::clamp(static_cast<float>(model->worldBound.fRadius) * 0.6F, 4.0F, 40.0F));
        return out;
    }
    Scintilla::Pose::Mat rotate{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) rotate[i][j] = model->world.rotate.entry[i][j];
    if (RotationsTransposed()) rotate = Scintilla::Pose::Transpose(rotate);
    const double scale = model->world.scale;
    const auto& at = model->world.translate;
    for (int i = 0; i < 8; ++i) {
        const auto p = Scintilla::Pose::Apply(rotate, {(i & 1 ? high.x : low.x) * scale, (i & 2 ? high.y : low.y) * scale,
            (i & 4 ? high.z : low.z) * scale});
        out.push_back({at.x + static_cast<float>(p.x), at.y + static_cast<float>(p.y), at.z + static_cast<float>(p.z)});
    }
    return out;
}

// How much of a thing the camera cannot see, 0 to 1: lines from the eye to a few places on it.
double Hidden(RE::PlayerCharacter& player, RE::TESObjectREFR& ref, const RE::NiPoint3& eye) {
    auto spots = SpotsOf(ref);
    if (const auto* model = ref.Get3D(); model && !Body(ref)) {  // and one to each side of its middle
        const auto& middle = model->worldBound.center;
        const float dx = middle.x - eye.x, dy = middle.y - eye.y, flat = std::max(1.0F, std::hypot(dx, dy));
        const float out = std::min(static_cast<float>(model->worldBound.fRadius) * 0.5F, 25.0F);
        spots.Add({middle.x + dy / flat * out, middle.y - dx / flat * out, middle.z});
        spots.Add({middle.x - dy / flat * out, middle.y + dx / flat * out, middle.z});
    }
    const std::size_t looks = std::min<std::size_t>(spots.count, 4);
    std::size_t seen = 0;
    for (std::size_t i = 0; i < looks; ++i)
        if (CanSee(player, ref, eye, spots.at[i])) ++seen;
    return looks ? 1.0 - static_cast<double>(seen) / static_cast<double>(looks) : 0.0;
}

void Note(RE::PlayerCharacter& player, RE::TESObjectREFR* ref) {
    shown = ref && Usable(player, *ref) && InReach(player, *ref) ? RE::ObjectRefHandle{ref->GetHandle()}
                                                                : RE::ObjectRefHandle{};
}

bool Busy() {
    const auto* ui = RE::UI::GetSingleton();
    return !ui || ui->GetMenuOpen(RE::BSFixedString("WorkshopMenu")) || ui->GetMenuOpen(RE::BSFixedString("VATSMenu")) ||
        ui->GetMenuOpen(RE::BSFixedString("DialogueMenu"));
}

// How often the game has asked what is under the crosshair, and how often there was anything there at all.
unsigned asked = 0, askedSolid = 0;

RE::TESObjectREFR* Activate(RE::NiAVObject* object) {
    ++asked;
    ++calls;
    if (object) ++askedSolid;
    auto* found = activateOriginal(object);
    overrode = false;
    const auto answer = [](RE::TESObjectREFR* ref) {
        prompted = ref ? RE::ObjectRefHandle{ref->GetHandle()} : RE::ObjectRefHandle{};
        return ref;
    };
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return answer(found);
    // Whether or not the weapon is up: otherwise aiming would bring up a loot list from across the room.
    if (found && TooFar(*player, *found) && !Busy()) found = nullptr;
    if (!watching) return answer(found);
    if (!active) { Note(*player, found); return answer(found); }
    const bool reached = found && Usable(*player, *found) && InReach(*player, *found);
    crosshair = reached ? RE::ObjectRefHandle{found->GetHandle()} : RE::ObjectRefHandle{};
    // The crosshair's own thing has had its say in the ranking, so what was chosen stands.
    const auto ref = offered.get();
    if (!ref || !Usable(*player, *ref)) {
        // A lengthened ray must not bring up things across the room.
        auto* kept = stretched && found && !reached ? nullptr : found;
        Note(*player, kept);
        return answer(kept);
    }
    Note(*player, ref.get());
    overrode = true;
    return answer(ref.get());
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

// For the log: whether the game takes up a body that is offered, or never asks while standing over it.
void Watch(RE::PlayerCharacter& player) {
    static std::uint32_t watched = 0;
    static int looks = 0, told = 0;
    const auto ref = offered.get();
    if (!ref || !Body(*ref) || offeredID != watched) {
        watched = ref && Body(*ref) ? offeredID : 0;
        looks = 0;
        asked = askedSolid = 0;
        return;
    }
    if (++looks != 10 || told >= 30) return;  // a second after it was first offered
    ++told;
    const auto taken = shown.get();
    const auto at = Where(*ref);
    spdlog::info("Select: body {:08X} {} by the game's prompt (asked {} times, {} with something under the crosshair, "
        "{:.0f} away, {:.0f} below, sneaking {}, long ray {})", offeredID,
        taken && taken->GetFormID() == offeredID ? "taken up" : "NOT taken up", asked, askedSolid,
        Flat(player.data.location, at), player.data.location.z - at.z, player.IsSneaking(), stretched);
}

// Test builds only: the game's own crosshair code is written out, so that how it keeps what it found can be read.
void DumpPick(std::uintptr_t update, std::uintptr_t find) {
    MEMORY_BASIC_INFORMATION memory{};
    if (!VirtualQuery(reinterpret_cast<const void*>(update), &memory, sizeof(memory))) return;
    const auto end = reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize;
    const auto size = std::min<std::uintptr_t>(0x2400, end - update);
    std::ofstream out("Data/F4SE/Plugins/WastelandInstinct_pick.bin", std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(update), static_cast<std::streamsize>(size));
    const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    spdlog::info("Select: crosshair code at {:x}, {:x} bytes written (finder at {:x})", update - base, size, find - base);
}

}

double Flat(const RE::NiPoint3& a, const RE::NiPoint3& b) { return std::hypot(a.x - b.x, a.y - b.y); }

// Radians between where `from` faces and the way to `to`.
double OffHeading(const RE::TESObjectREFR& from, const RE::NiPoint3& to) {
    const auto& a = from.data.location;
    return std::abs(std::remainder(std::atan2(to.x - a.x, to.y - a.y) - from.data.angle.z, 2.0 * std::numbers::pi));
}

std::optional<RE::NiPoint3> Face(const RE::TESObjectREFR& ref) {
    auto* model = ref.Get3D();
    if (!model) return std::nullopt;
    static const RE::BSFixedString head{"HEAD"};
    if (const auto* node = model->GetObjectByName(head)) return node->world.translate;
    return model->worldBound.center;
}

bool Person(const RE::Actor& actor) {
    bool person = false;
    if (actor.race)
        actor.race->ForEachKeyword([&](RE::BGSKeyword* keyword) {
            if (keyword && keyword->GetFormID() == 0x00013794) person = true;  // ActorTypeNPC
            return person ? RE::BSContainer::ForEachResult::kStop : RE::BSContainer::ForEachResult::kContinue;
        });
    return person;
}

const RE::TESObjectWEAP::InstanceData* Instance(const RE::ExtraDataList* extra) {
    const auto* data = extra ? extra->GetByType<RE::ExtraInstanceData>() : nullptr;
    return data ? static_cast<const RE::TESObjectWEAP::InstanceData*>(data->data.get()) : nullptr;
}

// Damage of the gun in hand; 0 without one.
int DamageInHand(RE::PlayerCharacter& player) {
    auto* process = player.currentProcess;
    auto* middleHigh = process ? process->middleHigh : nullptr;
    if (!middleHigh) return 0;
    RE::BSAutoLock lock{middleHigh->equippedItemsLock};
    for (auto& equipped : middleHigh->equippedItems) {
        auto* weapon = equipped.item.object ? equipped.item.object->As<RE::TESObjectWEAP>() : nullptr;
        if (!weapon || equipped.equipIndex.index != 0 || weapon->weaponData.type.get() != RE::WEAPON_TYPE::kGun) continue;
        const auto* instance = static_cast<const RE::TESObjectWEAP::InstanceData*>(equipped.item.instanceData.get());
        return instance ? instance->attackDamage : weapon->weaponData.attackDamage;
    }
    return 0;
}

std::optional<Scintilla::Head::Kind> Interesting(RE::PlayerCharacter& player, RE::TESObjectREFR& ref, int inHand) {
    using Kind = Scintilla::Head::Kind;
    if (&ref == &player || ref.IsDisabled() || ref.IsDeleted() || !ref.Get3D()) return std::nullopt;
    auto* base = ref.GetObjectReference();
    if (!base) return std::nullopt;
    if (auto* actor = ref.As<RE::Actor>()) {
        if (actor->IsDead(false)) return Kind::Body;
        return Person(*actor) ? std::nullopt : std::optional(Kind::Creature);
    }
    if (base->GetFormID() == 0x0000000F) return Kind::Caps;
    if (auto* weapon = base->As<RE::TESObjectWEAP>()) {
        const auto* extra = ref.extraList.get();
        if (!Scintilla::Mods::LegendaryEffects(extra).empty()) return Kind::Weapon;
        if (weapon->weaponData.type.get() != RE::WEAPON_TYPE::kGun || inHand <= 0) return std::nullopt;
        const auto* instance = Instance(extra);
        const int damage = instance ? instance->attackDamage : weapon->weaponData.attackDamage;
        if (damage > inHand) return Kind::Weapon;
    }
    return std::nullopt;
}

void ConfigureSelect(const SelectOptions& chosen) {
    picking = chosen;
    spdlog::info("Select: {} (skip empty {}, skip clutter {}, floating name {}, next button {:04x}, circles {})",
        picking.enabled ? "on" : "off", picking.skipEmpty, picking.skipClutter, picking.floatName, picking.next,
        picking.circles ? std::format("{:.0f}%", picking.circleSize * 100) : std::string("off"));
    spdlog::info("Select: items {}, containers {}, bodies {}, people {}, doors {}, furniture {}; plain view {}, reach "
        "mark {}, frame {}", picking.items, picking.containers, picking.bodies, picking.people, picking.doors,
        picking.furniture, picking.plainView, picking.reachMark, picking.frame);
}

RE::Setting* IniSetting(const char* name) {
    auto* prefs = RE::INIPrefSettingCollection::GetSingleton();
    auto* ini = RE::INISettingCollection::GetSingleton();
    if (Genuine(prefs, REL::Relocation<std::uintptr_t>{RE::VTABLE::INIPrefSettingCollection[0]}.address()))
        if (auto* setting = prefs->GetSetting(name)) return setting;
    if (Genuine(ini, REL::Relocation<std::uintptr_t>{RE::VTABLE::INISettingCollection[0]}.address()))
        return ini->GetSetting(name);
    return nullptr;
}

RE::NiPointer<RE::TESObjectREFR> PromptTarget() { return prompted.get(); }
// The game only asks when its ray lands on something, so the last answer can be old: it has to be near still.
bool PromptInReach(RE::PlayerCharacter& player) {
    const auto ref = shown.get();
    return ref && !ref->IsDisabled() && !ref->IsDeleted() && Usable(player, *ref) && InReach(player, *ref);
}
void SetSelectReach(double flat) { handReach = flat; }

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
    DumpPick(update, find);
    static REL::Trampoline trampoline{ "WastelandInstinct_Select" };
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
    watching = !menu && camera && view && camera->currentState &&
        camera->currentState->id.get() == RE::CameraStates::k3rdPerson && !FacingForAction() && !Busy() &&
        player.lifeState == 0 && !RE::PowerArmor::ActorInPowerArmor(player);
    active = watching && picking.enabled;
    if (!watching) shown = {};
    Label(player, view);
    const auto* ui = RE::UI::GetSingleton();
    if ((picking.circles || picking.reachMark || picking.frame) && watching && ui &&
        !ui->GetMenuOpen(RE::BSFixedString("FavoritesMenu")) &&
        !Scintilla::Live::LatestNativeHud().hidden && !HudPutAway())
        MarkStep(player, delta, *view);
    else
        ClearCircles();
    const auto pad = Scintilla::Live::ReadPadAim();
    const bool stepPressed = picking.next && (pad.buttons & picking.next) != 0 && (wasButtons & picking.next) == 0;
    wasButtons = pad.buttons;
    if (!active) {
        offered = {}; offeredID = 0; named = {}; namedID = 0; gather.on = false; pinned = 0; crosshair = {};
        Stretch(false);
        Borrow(picking.next, false, pad.buttons);
        return;
    }

    const double x = view->worldToCam[0][0], y = view->worldToCam[0][1];
    if (!(std::hypot(x, y) > 1e-5)) return;
    const double heading = std::atan2(-y, x);
    const auto& at = player.data.location;

    if (stepPressed) wait = 0;  // step at once

    // Checked every frame: something named a moment ago that is now gone has been picked up.
    gather.Step(heading, at.x, at.y, std::max(std::hypot(pad.x, pad.y), std::hypot(pad.lx, pad.ly)));
    if (namedID) {
        const auto before = named.get();
        if (!before || before->IsDisabled() || before->IsDeleted() || !before->Get3D()) {
            gather.Taken(heading, at.x, at.y);
            pinned = 0;
            offered = {};
            offeredID = 0;
            wait = 0;
        }
    }
    const auto naming = shown.get();
    named = shown;
    namedID = naming && !naming->IsDisabled() && !naming->IsDeleted() ? naming->GetFormID() : 0;

    if ((wait -= delta) > 0) return;
    wait = kLookSeconds;

    const auto aim = ReadAim(*view);
    if (!aim) return;
    const double cone = std::min(kCone * picking.aim, 1.4);
    // What the game's ray is on now, if it asked since the last look.
    const auto under = calls != callsSeen ? crosshair.get() : RE::NiPointer<RE::TESObjectREFR>{};
    callsSeen = calls;
    const std::uint32_t underID = under ? under->GetFormID() : 0;

    std::vector<Candidate> found;
    std::vector<RE::TESObjectREFR*> refs;
    auto* world = RE::TES::GetSingleton();
    if (!world) return;
    world->ForEachReferenceInRange(at, static_cast<float>(kReach * 2.0), [&](RE::TESObjectREFR* ref) {
        if (!ref) return RE::BSContainer::ForEachResult::kContinue;
        const auto penalty = Usable(player, *ref);
        if (!penalty) return RE::BSContainer::ForEachResult::kContinue;
        if (TooFar(player, *ref)) return RE::BSContainer::ForEachResult::kContinue;
        const bool aimed = ref->GetFormID() == underID;  // looking straight at a thing always works
        if (!aimed && !Worth(*ref)) return RE::BSContainer::ForEachResult::kContinue;
        const auto spots = SpotsOf(*ref);
        const double distance = Nearest(player, spots);
        if (distance > kReach) return RE::BSContainer::ForEachResult::kContinue;
        const auto* base = ref->GetObjectReference();
        found.push_back({ref->GetFormID(), Angle(*aim, spots), distance, *penalty, Price(*ref),
            base->GetFormID() == 0x0000000F, aimed});
        refs.push_back(ref);
        return RE::BSContainer::ForEachResult::kContinue;
    });

    // The best few are looked at from the camera, so that what can be seen well comes first. The rest stay behind.
    if (picking.plainView) {
        std::vector<std::pair<double, std::size_t>> order;
        for (std::size_t i = 0; i < found.size(); ++i)
            if (gather.on || Within(found[i], cone)) order.emplace_back(Score(found[i], cone), i);
        std::sort(order.begin(), order.end());
        constexpr std::size_t kLooked = 8;
        for (std::size_t k = 0; k < order.size(); ++k) {
            const std::size_t i = order[k].second;
            found[i].hidden = k < kLooked ? Hidden(player, *refs[i], aim->eye) : 1.0;
        }
    }

    const auto seen = [&](std::uint32_t id) {
        for (std::size_t i = 0; i < found.size(); ++i)
            if (found[i].id == id)
                return found[i].crosshair || InSight(player, *refs[i]) ? refs[i] : nullptr;
        return static_cast<RE::TESObjectREFR*>(nullptr);
    };
    const auto offer = [&](RE::TESObjectREFR* ref, std::uint32_t id) {
        if (id != offeredID) {
            offered = RE::ObjectRefHandle{ref->GetHandle()};
            if (reports < 40) {
                ++reports;
                spdlog::info("Select: offering {:08X} '{}'", id, ref->GetDisplayFullName());
            }
        }
    };

    // The button steps down the ranking, best first, and coming back to the top lets go. While there is only one
    // thing the button is left to the favourite on it.
    std::vector<std::uint32_t> visible;
    for (const auto id : InView(found, cone)) {
        if (seen(id)) visible.push_back(id);
        if (!stepPressed && !pinned && visible.size() >= 2) break;
    }
    if (pinned && std::find(visible.begin(), visible.end(), pinned) == visible.end()) pinned = 0;
    if (stepPressed && !visible.empty()) {
        const auto to = After(visible, pinned ? pinned : visible.front());
        pinned = to == visible.front() ? 0 : to;
        spdlog::info("Select: stepped to {:08X} ({} close by)", to, visible.size());
    }
    Borrow(picking.next, picking.next && (visible.size() >= 2 || pinned), pad.buttons);

    std::uint32_t chosen = 0;
    if (pinned)
        if (auto* ref = seen(pinned)) {
            chosen = pinned;
            offer(ref, chosen);
        }
    // Best first; the first one that can be seen is the one offered.
    while (!chosen && !found.empty()) {
        const auto id = Pick(found, offeredID, gather.on, cone);
        if (!id) break;
        if (auto* ref = seen(id)) {
            chosen = id;
            offer(ref, id);
            break;
        }
        std::size_t i = 0;
        while (i < found.size() && found[i].id != id) ++i;
        found.erase(found.begin() + static_cast<std::ptrdiff_t>(i));
        refs.erase(refs.begin() + static_cast<std::ptrdiff_t>(i));
    }
    if (!chosen) offered = {};
    offeredID = chosen;
    Stretch(chosen != 0);
    Watch(player);
}

void ClearCircles() {
    if (!marksShowing) return;
    marksShowing = false;
    marksSent.clear();
    if (!GameMarksFailed()) { GameMarks({}, 1.0); return; }
    if (!domReady || !ViewValid()) return;
    api->InteropCall(g_view, "hudMarks", "null");
    if (!InspectShowing() && !MarkerShowing() && !DamageShowing() && !SpotsShowing() && !EnemyCardShowing()) api->Hide(g_view);
}

// Only circles on the overlay page keep the page up.
bool CirclesShowing() { return marksShowing && GameMarksFailed(); }

void RestorePick() { Stretch(false); }

std::optional<RE::NiPoint3> SelectedPoint(RE::PlayerCharacter& player) {
    const auto ref = shown.get();
    if (!watching || !ref || !ref->Get3D() || !InReach(player, *ref)) return std::nullopt;
    return ref->Get3D()->worldBound.center;
}

std::optional<RE::NiPoint3> TalkerPoint(RE::PlayerCharacter& player, float delta) {
    if ((talkerWait -= delta) <= 0) {
        talkerWait = 0.25;
        RE::ObjectRefHandle found;
        double nearest = 350.0;
        if (auto* lists = RE::ProcessLists::GetSingleton())
            for (const auto& handle : lists->highActorHandles) {
                const auto actor = handle.get();
                if (!actor || actor.get() == &player || actor->IsDead(false) || !actor->Get3D()) continue;
                const double distance = Flat(player.data.location, actor->data.location);
                // Talking to the character: close, facing them, not an enemy, and a voice line playing.
                if (distance >= nearest || OffHeading(*actor, player.data.location) > 1.0) continue;
                if (actor->GetHostileToActor(&player)) continue;
                const auto* high = actor->currentProcess ? actor->currentProcess->high : nullptr;
                const float voice = actor->voiceTimer, lines = high ? high->voiceTimer : 0.0F;
                if (!(voice > 0 || lines > 0 || actor->IsTalking())) continue;
                nearest = distance;
                found = RE::ObjectRefHandle{actor->GetHandle()};
                if (talkReports < 20) {
                    ++talkReports;
                    spdlog::info("Head: {:08X} is talking (timers {:.2f} {:.2f}, state {})", actor->GetFormID(), voice,
                        lines, high ? static_cast<int>(high->voiceState.get()) : -1);
                }
            }
        talker = found;
        // A voice that never stops is not a conversation.
        talking = found ? talking + 0.25 : 0;
    }
    const auto ref = talker.get();
    return ref && talking < 20 ? Face(*ref) : std::nullopt;
}

std::optional<RE::NiPoint3> InterestPoint(RE::PlayerCharacter& player, float delta) {
    interestStep += delta;
    if ((interestWait -= delta) <= 0) {
        interestWait = 0.2;
        const int inHand = DamageInHand(player);
        const auto& at = player.data.location;
        std::vector<Scintilla::Head::Sight> seen;
        std::vector<RE::TESObjectREFR*> refs;
        if (auto* world = RE::TES::GetSingleton())
            world->ForEachReferenceInRange(at, static_cast<float>(Scintilla::Head::kNotice), [&](RE::TESObjectREFR* ref) {
                if (!ref || std::abs(ref->data.location.z - at.z) > 200) return RE::BSContainer::ForEachResult::kContinue;
                const auto kind = Interesting(player, *ref, inHand);
                if (!kind) return RE::BSContainer::ForEachResult::kContinue;
                const auto& centre = ref->Get3D()->worldBound.center;
                const RE::NiPoint3 head{at.x, at.y, at.z + 105.0F};
                const double off = OffHeading(player, centre), distance = Flat(at, centre);
                if (off <= Scintilla::Head::kSide && CanSee(player, *ref, head, centre)) {
                    seen.push_back({ref->GetFormID(), *kind, distance, off});
                    refs.push_back(ref);
                }
                return RE::BSContainer::ForEachResult::kContinue;
            });
        const auto id = glance.Step(seen, std::min(interestStep, 0.5));
        interestStep = 0;
        RE::ObjectRefHandle next;
        for (std::size_t i = 0; i < seen.size(); ++i)
            if (seen[i].id == id) {
                next = RE::ObjectRefHandle{refs[i]->GetHandle()};
                if (next != interesting && glanceReports < 30) {
                    ++glanceReports;
                    spdlog::info("Head: glancing at {:08X} (kind {})", id, static_cast<int>(seen[i].kind));
                }
            }
        interesting = next;
    }
    const auto ref = interesting.get();
    if (!ref || !ref->Get3D()) return std::nullopt;
    return ref->Get3D()->worldBound.center;
}

void ResetSelect() {
    shown = {};
    offered = {};
    offeredID = 0;
    named = {};
    namedID = 0;
    gather.on = false;
    active = overrode = watching = false;
    pinned = 0;
    crosshair = {};
    Stretch(false);
    wasButtons = 0;
    Borrow(picking.next, false, 0);
    FloatName(std::nullopt);
    ClearCircles();
    marks.clear();
    markWait = 0;
    reports = 0;
    glance.Reset();
    interesting = talker = {};
    interestWait = talkerWait = talking = interestStep = 0;
    talkReports = glanceReports = 0;
}
}
