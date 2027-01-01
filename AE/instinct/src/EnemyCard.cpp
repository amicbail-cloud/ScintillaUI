// Reads what the game knows about the enemy locked on to, or under the crosshair, and hands it to the overlay as a
// panel. It only reads. Every hostile close by is watched too, so "for 0:14" counts from when it started.
#include "PluginState.h"
#include "Grab.h"
#include "EnemyCore.h"
#include "EnemyCard.h"
#include "LockOn.h"
#include "Select.h"
#include "Damage.h"
#include "Spot.h"
#include "Live.h"

namespace Scintilla::Plugin {
namespace {
using namespace Scintilla::Enemy;

constexpr double kReach = 100.0 * 70.0;  // game units
constexpr double kLookEvery = 0.2;       // seconds
constexpr double kLinger = 1.5;          // the panel stays this long after the crosshair leaves

bool on = false, right = false, up = false;
double solid = 0.65, size = 1.0, now = 0, wait = 0, linger = 0;
std::uint32_t shown = 0;
Watch watch;
std::string sent;
struct Moving { float x = 0, y = 0; double at = 0, speed = 0; };
std::map<std::uint32_t, Moving> moving;

// ---- Asking the game for an actor's combat state -------------------------------------------------------------------
// The game keeps a table of its script commands: a name, and the function that answers it. The table is found by that
// name, not by an address, and every step that reads game memory is guarded, so a miss means "not told", not a crash.

using Answer = bool (*)(RE::ConditionCheckParams&, void*, void*, float&);

struct Section { const std::uint8_t* at = nullptr; std::size_t size = 0; bool code = false; };

int Sections(Section* out, int room) noexcept {
    __try {
        const auto* base = reinterpret_cast<const std::uint8_t*>(GetModuleHandleW(nullptr));
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        const auto* section = IMAGE_FIRST_SECTION(nt);
        int count = 0;
        for (unsigned i = 0; i < nt->FileHeader.NumberOfSections && count < room; ++i, ++section)
            if (section->Characteristics & IMAGE_SCN_MEM_READ)
                out[count++] = {base + section->VirtualAddress, section->Misc.VirtualSize,
                    (section->Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0};
        return count;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

// The first place after `from` holding these bytes, which must follow a zero: a whole string, not the end of one.
const std::uint8_t* NextText(const Section& s, const char* text, std::size_t length, std::size_t from) noexcept {
    __try {
        for (std::size_t i = std::max<std::size_t>(from, 1); i + length <= s.size; ++i)
            if (s.at[i - 1] == 0 && s.at[i] == static_cast<std::uint8_t>(text[0]) && std::memcmp(s.at + i, text, length) == 0)
                return s.at + i;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return nullptr;
}

// A table entry naming the command at `name`: 0x50 bytes, its answering function 0x40 in.
std::uintptr_t FindEntry(const Section& s, std::uintptr_t name, const Section* all, int count) noexcept {
    __try {
        for (std::size_t i = 0; i + 0x50 <= s.size; i += 8) {
            if (*reinterpret_cast<const std::uintptr_t*>(s.at + i) != name) continue;
            const auto answer = *reinterpret_cast<const std::uintptr_t*>(s.at + i + 0x40);
            for (int c = 0; c < count; ++c)
                if (all[c].code && answer >= reinterpret_cast<std::uintptr_t>(all[c].at) &&
                    answer < reinterpret_cast<std::uintptr_t>(all[c].at) + all[c].size)
                    return answer;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return 0;
}

std::uintptr_t FindCommand(std::string_view name) {
    std::array<Section, 24> all{};
    const int count = Sections(all.data(), static_cast<int>(all.size()));
    const std::string whole{name};
    for (int s = 0; s < count; ++s) {
        if (all[s].code) continue;
        std::size_t from = 0;
        while (const auto* text = NextText(all[s], whole.c_str(), whole.size() + 1, from)) {
            from = static_cast<std::size_t>(text - all[s].at) + 1;
            for (int t = 0; t < count; ++t)
                if (!all[t].code)
                    if (const auto found = FindEntry(all[t], reinterpret_cast<std::uintptr_t>(text), all.data(), count))
                        return found;
        }
    }
    return 0;
}

// The answer is written as a float or, in some builds, a double, so there is room for either.
bool Call(Answer fn, RE::ConditionCheckParams& params, std::uint32_t (&room)[2]) noexcept {
    __try {
        fn(params, nullptr, nullptr, *reinterpret_cast<float*>(room));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// 0 not in combat, 1 fighting, 2 searching; -1 when the game cannot be asked.
int CombatState(RE::Actor& actor) {
    static bool looked = false;
    static Answer fn = nullptr;
    if (!looked) {
        looked = true;
        fn = reinterpret_cast<Answer>(FindCommand("GetCombatState"));
        if (fn) spdlog::info("Enemy: found the game's combat state check");
        else spdlog::warn("Enemy: the combat state check was not found, so searching is not told from fighting");
    }
    if (!fn) return -1;
    RE::ConditionCheckParams params;
    params.actionRef = &actor;
    alignas(8) std::uint32_t room[2] = {0, 0};
    if (!Call(fn, params, room)) {
        spdlog::warn("Enemy: asking for the combat state failed, not asking again");
        fn = nullptr;
        return -1;
    }
    double value = 0;
    if (room[1] != 0) std::memcpy(&value, room, sizeof(value));
    else {
        float single = 0;
        std::memcpy(&single, room, sizeof(single));
        value = single;
    }
    if (value != 0.0 && value != 1.0 && value != 2.0) {
        spdlog::warn("Enemy: the combat state came back as {}, not asking again", value);
        fn = nullptr;
        return -1;
    }
    return static_cast<int>(value);
}

// ---- The rest of what is read --------------------------------------------------------------------------------------

int SitState(const RE::ActorState* state) noexcept {
    __try {
        const int v = static_cast<int>(state->DoGetSitSleepState());
        return v >= 0 && v <= 8 ? v : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

bool Schedule(const RE::Actor* actor, int& hour, int& minute, int& duration) noexcept {
    __try {
        const auto* process = actor->currentProcess;
        const auto* package = process ? process->currentPackage.package : nullptr;
        if (!package) return false;
        hour = package->packSched.psData.hour;
        minute = package->packSched.psData.min;
        duration = package->packSched.psData.duration;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool Hostile(RE::PlayerCharacter& player, RE::Actor& actor) {
    return &actor != &player && !actor.IsDisabled() && !actor.IsDead(false) && actor.GetHostileToActor(&player);
}

double Distance(const RE::NiPoint3& a, const RE::NiPoint3& b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); }

Facts Read(RE::PlayerCharacter& player, RE::Actor& actor) {
    Facts f;
    f.inCombat = actor.IsInCombat();
    f.combat = CombatState(actor);
    const auto foe = actor.currentCombatTarget.get();
    f.onPlayer = foe && foe.get() == static_cast<RE::Actor*>(&player);
    if (foe && !f.onPlayer) {
        const char* name = foe->GetDisplayFullName();
        f.foe = name ? name : "";
    }
    // While searching there may be no target to name; an enemy searching near the player is taken to be after them.
    if (f.combat == 2 && !foe) f.onPlayer = true;
    f.sit = SitState(&actor);
    f.down = actor.lifeState == 7 || actor.lifeState == 8;
    f.knocked = actor.knockState != 0;

    const auto id = actor.GetFormID();
    const auto& at = actor.data.location;
    auto& m = moving[id];
    const double dt = now - m.at;
    if (dt > 0 && dt < 1.0) {
        const double speed = std::hypot(at.x - m.x, at.y - m.y) / dt;
        if (speed < 2000.0) m.speed += (speed - m.speed) * 0.5;
    } else if (dt != 0)
        m.speed = 0;
    m.x = at.x;
    m.y = at.y;
    m.at = now;
    f.speed = m.speed;
    return f;
}

std::string WeaponName(RE::Actor& actor) {
    auto* process = actor.currentProcess;
    auto* middleHigh = process ? process->middleHigh : nullptr;
    if (!middleHigh) return {};
    RE::BSAutoLock lock{middleHigh->equippedItemsLock};
    for (auto& equipped : middleHigh->equippedItems) {
        auto* weapon = equipped.item.object ? equipped.item.object->As<RE::TESObjectWEAP>() : nullptr;
        if (weapon && equipped.equipIndex.index == 0) return std::string(RE::TESFullName::GetFullName(*weapon));
    }
    return {};
}

int Whole(double v) { return static_cast<int>(std::lround(v)); }

void Figures(RE::Actor& actor, Card& card) {
    auto* values = RE::ActorValue::GetSingleton();
    if (!values) return;
    const auto read = [&](RE::ActorValueInfo* info) { return info ? actor.GetActorValue(*info) : 0.0F; };
    if (values->health) {
        card.health = std::max(0, static_cast<int>(std::ceil(read(values->health))));
        card.maxHealth = std::max(card.health, Whole(actor.GetPermanentActorValue(*values->health)));
    }
    const std::pair<const char*, RE::ActorValueInfo*> limbs[] = {{"Head", values->perceptionCondition},
        {"Body", values->enduranceCondition}, {"L arm", values->leftAttackCondition}, {"R arm", values->rightAttackCondition},
        {"L leg", values->leftMobiltyCondition}, {"R leg", values->rightMobilityCondition}};
    for (const auto& [name, info] : limbs)
        if (info) {
            const float v = read(info);
            card.limbs.emplace_back(name, v <= 0 ? 0 : std::clamp(Whole(v), 1, 100));
        }
    const std::pair<const char*, RE::ActorValueInfo*> resists[] = {{"Damage", values->damageResistance},
        {"Energy", values->energyResistance}, {"Rads", values->radExposureResistance},
        {"Poison", values->poisonResistance}};
    for (const auto& [name, info] : resists)
        if (info) card.resists.emplace_back(name, Whole(read(info)));
    const std::pair<const char*, RE::ActorValueInfo*> special[] = {{"STR", values->strength},
        {"PER", values->perception}, {"END", values->endurance}, {"CHA", values->charisma},
        {"INT", values->intelligence}, {"AGI", values->agility}, {"LCK", values->luck}};
    for (const auto& [name, info] : special)
        if (info) card.special.emplace_back(name, Whole(read(info)));
    const auto trait = [&](const char* what, RE::ActorValueInfo* info, Trait (*word)(int)) {
        if (!info) return;
        const Trait t = word(Whole(read(info)));
        if (t.word) card.temper.push_back({what, t.word, t.means});
    };
    trait("Bravery", values->confidence, Bravery);
    trait("Aggression", values->aggression, Aggression);
    trait("Backs up", values->assistance, Assistance);
}

// From the world to shares of the screen; nothing when behind the camera.
std::optional<std::pair<double, double>> Screen(const RE::NiCamera& view, const RE::NiPoint3& p) {
    const auto& m = view.worldToCam;
    const auto row = [&](int i) { return m[i][0] * p.x + m[i][1] * p.y + m[i][2] * p.z + m[i][3]; };
    const double depth = row(3);
    if (depth <= 1.0) return std::nullopt;
    return std::pair{(row(0) / depth + 1.0) / 2.0, (1.0 - row(1) / depth) / 2.0};
}

RE::NiPoint3 Chest(RE::Actor& actor) {
    if (auto* model = actor.Get3D()) return model->worldBound.center;
    auto at = actor.data.location;
    at.z += 90.0F;
    return at;
}

void Put(const std::string& text) {
    if (text == sent && text == "null") return;
    if (!domReady || !ViewValid()) return;
    const bool gone = text == "null";
    if (!gone) api->Show(g_view);
    if (text != sent) api->InteropCall(g_view, "hudEnemy", text.c_str());
    sent = text;
    up = !gone;
    if (!InspectShowing() && gone && !MarkerShowing() && !DamageShowing() && !CirclesShowing() && !SpotsShowing()) api->Hide(g_view);
}

void Update(RE::PlayerCharacter& player, double step) {
    const auto* view = RE::Main::WorldRootCamera();
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!view || !lists) { Put("null"); return; }
    const auto& camera = view->world.translate;
    const auto& m = view->worldToCam;
    const double wide = std::hypot(m[0][0], m[0][1], m[0][2]), high = std::hypot(m[1][0], m[1][1], m[1][2]);
    const double aspect = wide > 0 && high > 0 ? high / wide : 16.0 / 9.0;

    std::vector<Shape> shapes;
    std::map<std::uint32_t, std::pair<Doing, Watch::Since>> doing;
    for (const auto& handle : lists->highActorHandles) {
        const auto actor = handle.get();
        if (!actor || !Hostile(player, *actor)) continue;
        const auto& at = actor->data.location;
        const double distance = Distance(at, player.data.location);
        if (distance > kReach) continue;
        const auto id = actor->GetFormID();
        const Doing what = Describe(Read(player, *actor));
        doing[id] = {what, watch.Note(id, what, now)};
        auto* model = actor->Get3D();
        if (!model) continue;
        const auto& bound = model->worldBound;
        RE::NiPoint3 top = bound.center;
        top.z += bound.fRadius * 0.6F;
        const auto feet = Screen(*view, at), head = Screen(*view, top);
        if (!feet || !head) continue;
        // Half a figure's width: a third of the bounding radius, as it looks at that depth.
        const double depth = m[3][0] * bound.center.x + m[3][1] * bound.center.y + m[3][2] * bound.center.z + m[3][3];
        const double half = depth > 1.0 ? bound.fRadius * 0.33 * high / depth / 2.0 : 0.0;
        shapes.push_back({id, feet->first, feet->second, head->first, head->second, half, distance});
    }
    watch.Forget(now);

    const std::uint32_t locked = LockedTarget();
    std::uint32_t id = locked && doing.contains(locked) ? locked : 0;
    if (!id) {
        // Through walls nothing is picked: the nearest under the crosshair that can be seen.
        std::erase_if(shapes, [&](const Shape& s) {
            if (!Crosshair({s}, aspect)) return true;
            auto* actor = RE::TESForm::GetFormByID<RE::Actor>(s.id);
            return !actor || !CanSee(player, *actor, camera, Chest(*actor));
        });
        id = Crosshair(shapes, aspect).value_or(0);
    }
    if (id) {
        linger = kLinger;
        if (id != shown) spdlog::info("Enemy: panel on {:08X}{}", id, id == locked ? " (locked)" : "");
        shown = id;
    } else if ((linger -= step) > 0 && doing.contains(shown))
        id = shown;
    auto* actor = id ? RE::TESForm::GetFormByID<RE::Actor>(id) : nullptr;
    if (!actor) { shown = 0; Put("null"); return; }

    Card card;
    card.right = right;
    card.locked = id == locked;
    card.solid = solid;
    card.size = size;
    const char* name = actor->GetDisplayFullName();
    card.name = name && *name ? name : "Unnamed";
    card.sub = std::format("Level {}", actor->GetLevel());
    if (actor->race)
        if (const auto race = RE::TESFullName::GetFullName(*actor->race); !race.empty()) card.sub += " · " + std::string(race);
    if (const auto weapon = WeaponName(*actor); !weapon.empty()) card.sub += " · " + weapon;
    card.meters = Whole(Distance(actor->data.location, player.data.location) / 70.0);

    const auto& [what, since] = doing.at(id);
    card.kind = what.kind;
    card.title = what.title;
    card.since = (since.fromStart ? "for " : "over ") + Clock(since.seconds);

    if (what.kind == Kind::Fight || what.kind == Kind::Search) {
        const auto eye = [&] {
            auto at = actor->data.location;
            at.z += 110.0F;
            return at;
        }();
        card.note = CanSee(player, player, eye, Chest(player)) ? "Clear line to you" : "No clear line to you";
    } else
        card.note = "Hasn't noticed you";
    if (actor->staggered) card.note += " · staggered";
    if (static_cast<int>(actor->gunState) == 4) card.note += " · reloading";

    if (what.kind == Kind::Search) {
        if (const auto typical = watch.TypicalSearch()) {
            const double remaining = *typical - since.seconds;
            card.left = remaining > 0 ? "gives up in about " + Clock(remaining) : "due to give up";
        } else
            card.left = "time left not known yet";
    } else if (what.kind == Kind::Calm || what.kind == Kind::Rest) {
        int hour = -1, minute = 0, duration = 0;
        std::optional<std::string> end;
        if (Schedule(actor, hour, minute, duration)) end = RoutineEnd(hour, minute, duration);
        card.left = end ? "routine ends about " + *end : "no set end";
    }

    Figures(*actor, card);
    static std::uint32_t told = 0;
    static unsigned lines = 0;
    if (id != told && lines < 40) {
        told = id;
        ++lines;
        spdlog::info("Enemy: {:08X} {}", id, Json(card));
    }
    Put(Json(card));
}
}

void ConfigureEnemyCard(const Scintilla::Ini& defaults, const Scintilla::Ini& changes) {
    const auto choice = [&](const char* key, int fallback) {
        for (const auto* ini : {&defaults, &changes})
            if (const auto it = ini->find(key); it != ini->end()) fallback = it->second;
        return fallback;
    };
    on = choice("bEnemyPanel", 1) != 0;
    right = choice("iEnemyPanelSide", 0) == 1;
    solid = 1.0 - std::clamp(choice("iEnemyPanelSeeThrough", 35), 0, 90) / 100.0;
    size = std::clamp(choice("iEnemyPanelSize", 100), 60, 150) / 100.0;
    if (!on) ResetEnemyCard();
}

void EnemyCardStep(RE::PlayerCharacter& player, double dt, bool menu) {
    if (!on || !session || menu || !player.GetParentCell() || Scintilla::Live::LatestNativeHud().hidden) {
        ClearEnemyCard();
        return;
    }
    const double step = std::clamp(dt, 0.0, 0.1);
    now += step;  // time stands still in menus, as it does for them
    if ((wait -= step) > 0) return;
    const double since = kLookEvery - wait;
    wait = kLookEvery;
    Update(player, since);
}

void ClearEnemyCard() {
    if (up) Put("null");
}

void ResetEnemyCard() {
    ClearEnemyCard();
    watch.Clear();
    moving.clear();
    shown = 0;
    linger = 0;
    wait = 0;
}

bool EnemyCardShowing() { return up; }
}
