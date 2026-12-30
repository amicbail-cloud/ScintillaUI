#include "PluginState.h"
#include "DamageHits.h"

#include <algorithm>
#include <cmath>

namespace Scintilla::Plugin {
std::atomic<std::uint32_t> lastHitId{0};
std::atomic<std::int64_t> lastHitAt{0};
std::atomic<bool> damageNumbers{true};
std::atomic<int> damageNumberSize{33};
namespace {
std::atomic<std::uint32_t> hitCount{0}, hurtCount{0}, hurtBy{0};
std::uint32_t hitShown = 0, hurtShown = 0;
}
std::int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
}
namespace {
RE::BSTEventSource<RE::TESHitEvent>* HitEventSource() {
#if defined(SCINTILLA_AE)
    AE_GATE("bTarget", nullptr);
    return RE::TESHitEvent::GetEventSource();
#else
    using func_t = RE::BSTEventSource<RE::TESHitEvent>* (*)();
    static REL::Relocation<func_t> func{ REL::RelocationID(1411899, 2201886) };
    return func();
#endif
}
// A floating number over whoever was hit. Drawn on the main thread, where the camera can be read.
void DrawDamage(const Scintilla::Damage::Pending& hit) {
    if (!damageNumbers || !session || !domReady || !ViewValid() || !liveShown) return;
    if (const auto message = Scintilla::Damage::Build(hit, damageNumberSize))
        api->InteropCall(g_view, "hudDamage", message->c_str());
}
class HitWatch final : public RE::BSTEventSink<RE::TESHitEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent& event, RE::BSTEventSource<RE::TESHitEvent>*) override {
#if defined(SCINTILLA_AE)
        if (!Scintilla::AE::Enabled("bTarget")) return RE::BSEventNotifyControl::kContinue;
#endif
        try {
            if (damageNumbers)
                if (const auto hit = Scintilla::Damage::Read(event)) Queue([copy = *hit] { DrawDamage(copy); });
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (player && event.cause.get() == player && event.target && event.target.get() != player && event.target->As<RE::Actor>()) {
                lastHitId.store(event.target->GetFormID());
                lastHitAt.store(NowMs());
                ++hitCount;
            } else if (player && event.cause && event.target.get() == player && event.cause.get() != player && event.cause->As<RE::Actor>()) {
                hurtBy.store(event.cause->GetFormID());
                ++hurtCount;
            }
        } catch (...) {}
        return RE::BSEventNotifyControl::kContinue;
    }
} hitWatch;
}

void ResetHitEvents() {
    hitCount.store(0);
    hurtCount.store(0);
    hitShown = hurtShown = 0;
}

// Each new hit is sent once. While the original HUD is showing them, ours are counted but not sent.
void AddHitEvents(Json& current, bool replaced) {
    if (const auto hits = hitCount.load(); hits != hitShown) {
        hitShown = hits;
        if (replaced && hits) current["hit"] = Json{{"n", hits}};
    }
    const auto hurts = hurtCount.load();
    if (hurts == hurtShown) return;
    hurtShown = hurts;
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* attacker = RE::TESForm::GetFormByID<RE::Actor>(hurtBy.load());
    if (!replaced || !player || !attacker) return;
    const double dx = attacker->data.location.x - player->data.location.x;
    const double dy = attacker->data.location.y - player->data.location.y;
    double angle = (std::atan2(dx, dy) - player->data.angle.z) * 180.0 / 3.14159265358979323846;
    angle = std::fmod(std::fmod(angle, 360.0) + 360.0, 360.0);
    current["damage"] = Json{{"n", hurts}, {"angle", static_cast<int>(std::lround(angle)) % 360}};
}

// Wasteland Instinct asks this, so the two never draw the same number twice.
extern "C" __declspec(dllexport) bool ScintillaDrawsDamage() { return damageNumbers && domReady; }

void RegisterHitWatch() {
    if (auto* hits = HitEventSource()) hits->RegisterSink(&hitWatch);
}

namespace {
// The summary the Pip-Boy shows under a quest (its newest log entry), read from the game's own Pip-Boy data.
std::string QuestSummary(std::uint32_t formId) {
#if defined(SCINTILLA_AE)
    AE_GATE("bEngineQuests", {});
    const auto readable = [](const void* p) {
        MEMORY_BASIC_INFORMATION info{};
        return p && VirtualQuery(p, &info, sizeof(info)) && info.State == MEM_COMMIT && !(info.Protect & (PAGE_NOACCESS | PAGE_GUARD));
    };
    auto* manager = RE::PipboyDataManager::GetSingleton();
    if (!readable(manager)) return {};
    auto& data = manager->questData;
    data.LockDataGroup();
    std::string out;
    static bool listed = false;
    if (readable(data.questArray)) {
        for (auto* element : data.questArray->elements) {
            if (!readable(element) || element->GetType() != RE::PipboyValue::kObject) continue;
            auto* quest = static_cast<RE::PipboyObject*>(element);
            std::uint32_t id = 0;
            RE::PipboyValue* text = nullptr;
            std::string names;
            for (const auto& [name, value] : quest->memberMap) {
                const std::string_view key{ name.c_str() };
                names += std::string(key) + " ";
                if (!readable(value)) continue;
                if (key == "formID" && value->GetType() == RE::PipboyValue::kUint32)
                    id = static_cast<RE::PipboyPrimitiveValue<std::uint32_t>*>(value)->m_value;
                else if (key == "desc" && value->GetType() == RE::PipboyValue::kString)
                    text = value;
            }
            if (!listed) {
                spdlog::info("Quest summary: Pip-Boy quest fields are {}", names);
                listed = true;
            }
            if (id != formId) continue;
            if (text) {
                // A Pip-Boy string keeps its text straight after the PipboyValue header.
                const auto* entry = reinterpret_cast<const RE::BSFixedStringCS*>(reinterpret_cast<const std::byte*>(text) + sizeof(RE::PipboyValue));
                out = Scintilla::Live::ToUtf8(entry->c_str());
            }
            break;
        }
    }
    data.UnlockDataGroup();
    return out;
#else
    (void)formId;
    return {};
#endif
}
struct QuestSeen { std::string text; std::vector<std::pair<std::string, bool>> objectives; };
std::map<std::uint32_t, QuestSeen> questsSeen;
}
bool questBaseline = false;
void QuestEvents(const Scintilla::Pipboy::Snapshot& pip, Json& message) {
    if (!pip.connected || pip.quests.empty()) { questBaseline = false; return; }
    std::map<std::uint32_t, QuestSeen> now;
    for (const auto& q : pip.quests) {
        QuestSeen seen{q.text, {}};
        for (const auto& o : q.objectives) seen.objectives.emplace_back(o.text, o.completed);
        now[q.formId] = std::move(seen);
    }
    if (!questBaseline) { questsSeen = std::move(now); questBaseline = true; return; }
    Json banners = Json::array(), lines = Json::array();
    for (const auto& [id, q] : now) {
        const auto before = questsSeen.find(id);
        const auto firstOpen = [&]() -> std::string {
            for (const auto& [text, done] : q.objectives) if (!done) return text;
            return {};
        };
        // The pop-out panel: the whole quest, with what has just changed picked out.
        if (questPanel && id != 0) {
            const auto was = [&](const std::string& text) -> int {
                if (before == questsSeen.end()) return -1;
                for (const auto& [t, d] : before->second.objectives) if (t == text) return d ? 1 : 0;
                return -1;
            };
            Json steps = Json::array();
            bool changed = false, done = !q.objectives.empty();
            for (const auto& [text, finished] : q.objectives) {
                const bool just = was(text) != (finished ? 1 : 0);
                changed = changed || just;
                done = done && finished;
                steps.push_back(Json{{"t", text}, {"done", finished}, {"just", just}});
            }
            if (before != questsSeen.end() && !changed) continue;
            while (steps.size() > 6) steps.erase(steps.begin());
            Json panel{{"eyebrow", done ? "Quest completed" : before == questsSeen.end() ? "New quest" : "Quest updated"},
                       {"title", Scintilla::Live::CleanName(q.text, false)}, {"objectives", steps}, {"panel", true}};
            if (done) panel["tone"] = "good";
            if (auto summary = QuestSummary(id); !summary.empty()) panel["summary"] = std::move(summary);
            banners.push_back(std::move(panel));
            continue;
        }
        if (before == questsSeen.end()) {
            if (id == 0) continue;
            if (questHideUnstarted && std::none_of(q.objectives.begin(), q.objectives.end(), [](const auto& o) { return !o.second; })) continue;
            Json banner{{"eyebrow", "Quest started"}, {"title", Scintilla::Live::CleanName(q.text, false)}};
            if (auto open = firstOpen(); !open.empty()) banner["objectives"] = Json::array({Json{{"t", open}}});
            banners.push_back(std::move(banner));
            continue;
        }
        const auto wasDone = [&](const std::string& text) -> int {
            for (const auto& [t, d] : before->second.objectives) if (t == text) return d ? 1 : 0;
            return -1;
        };
        bool allDone = !q.objectives.empty(), allDoneBefore = !before->second.objectives.empty();
        for (const auto& [t, d] : before->second.objectives) allDoneBefore = allDoneBefore && d;
        for (const auto& [text, done] : q.objectives) {
            allDone = allDone && done;
            const int was = wasDone(text);
            if (was == 0 && done) lines.push_back(Json{{"text", text}, {"sub", "Objective completed · " + Scintilla::Live::CleanName(q.text, false)}, {"kind", "quest"}});
            else if (was == -1 && !done) lines.push_back(Json{{"text", text}, {"sub", id == 0 ? std::string("Miscellaneous") : Scintilla::Live::CleanName(q.text, false)}, {"kind", "quest"}});
        }
        if (id != 0 && allDone && !allDoneBefore) {
            Json last = Json::array();
            if (!q.objectives.empty()) last.push_back(Json{{"t", q.objectives.back().first}, {"done", true}});
            Json banner{{"eyebrow", "Quest completed"}, {"title", Scintilla::Live::CleanName(q.text, false)}, {"objectives", last}, {"tone", "good"}};
            banners.push_back(std::move(banner));
        }
    }
    questsSeen = std::move(now);
    for (std::size_t i = 0; i < banners.size(); ++i) {
        if (i == 0 && !message.contains("quest")) message["quest"] = banners[i];
        else Send(Json{{"quest", banners[i]}});
    }
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (i == 0 && !message.contains("notify")) message["notify"] = lines[i];
        else Send(Json{{"notify", lines[i]}});
    }
}

namespace {
std::vector<std::string> shownMessages;
}
bool messagesBaseline = false;
void HudTextFields(Json& current, Json& message, const Scintilla::Live::HudText& t) {
    if (!t.ok) return;
    if (t.rolloverShown) {
        Json keys = Json::array();
        for (const auto& [key, label] : t.keys) {
            Json k{{"text", Scintilla::Live::CleanName(label, false)}};
            if (!key.empty()) k["key"] = key;
            keys.push_back(std::move(k));
        }
        Json p{{"name", Scintilla::Live::CleanName(t.rolloverName, false)}, {"keys", keys}};
        if (t.crime) p["crime"] = true;
        if (itemInfo) {
            if (auto info = Scintilla::Live::ReadAimed(p["name"].get<std::string>()); !info.is_null() && !info.empty()) p["info"] = std::move(info);
        }
        current["prompt"] = std::move(p);
    } else current["prompt"] = nullptr;
    current["promptAt"] = nullptr;
    if (floatingPrompt && t.rolloverShown)
        if (const auto at = Scintilla::Live::PromptPlace())
            current["promptAt"] = Json::array({std::round((*at)[0] * 1000) / 1000, std::round((*at)[1] * 1000) / 1000});
    current["subtitle"] = t.subtitleShown ? Json{{"who", t.who}, {"line", t.line}, {"ms", 60000}} : Json(nullptr);
    current["message"] = t.tutorialShown ? Json{{"text", t.tutorial}, {"ms", 60000}} : Json(nullptr);
    std::vector<std::string> fresh;
    for (const auto& m : t.messages)
        if (std::find(shownMessages.begin(), shownMessages.end(), m) == shownMessages.end()) fresh.push_back(m);
    shownMessages = t.messages;
    if (!messagesBaseline) { messagesBaseline = true; return; }
    const auto has = [](std::string text, std::string_view part) {
        for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return text.find(part) != std::string::npos;
    };
    bool first = true;
    for (const auto& text : fresh) {
        if (auto done = Scintilla::Mods::ChallengeFromMessage(text)) { Send(Json{{"challengeComplete", *done}}); continue; }
        Scintilla::Live::NoteSurvivalMessage(text);
        if (Scintilla::Mods::HasKarma() && has(text, "karma")) continue;
        if (Scintilla::Mods::HasReputation() && (has(text, "fame") || has(text, "infamy"))) continue;
        Json line{{"text", Scintilla::Live::CleanName(text, false)}, {"kind", "item"}};
        if (first && !message.contains("notify")) message["notify"] = std::move(line);
        else Send(Json{{"notify", line}});
        first = false;
    }
}

std::map<std::string, float> affinitySeen;
std::optional<std::string> localFactionSeen;
bool localFactionBaseline = false;

void ModFields(Json& current, const Scintilla::Pipboy::Snapshot& pip, int enemies) {
    if (auto karma = Scintilla::Mods::ReadKarma(); !karma.is_null()) current["karma"] = std::move(karma);
    if (Scintilla::Mods::HasArmorPlates()) current["armor"] = Scintilla::Mods::ReadArmorPlates();
    if (auto challenges = Scintilla::Mods::ReadChallenges(pip); !challenges.is_null()) current["challenges"] = std::move(challenges);
    current["settlementAttack"] = Scintilla::Mods::ReadAttack(pip, enemies);
    Json status;
    const auto faction = Scintilla::Mods::LocalFaction(&status);
    if (!localFactionBaseline || faction != localFactionSeen) {
        if (faction) Send(Json{{"reputation", status}});
        localFactionSeen = faction;
        localFactionBaseline = true;
    }
    current["faction"] = faction ? Json(*faction) : Json(nullptr);
}
void ModEvents(const Json& current) {
    for (auto& e : Scintilla::Mods::ReputationEvents()) { Send(Json{{"reputation", e}}); lastRepEvent = Clock::now(); }
    if (current.contains("party")) {
        const bool baseline = !affinitySeen.empty();
        std::map<std::string, float> now;
        for (const auto& m : current["party"]) {
            if (!m.contains("affinity") || !m["affinity"].is_number()) continue;
            const auto name = m.value("name", std::string{});
            const float value = m["affinity"].get<float>();
            now[name] = value;
            const auto before = affinitySeen.find(name);
            if (!baseline || before == affinitySeen.end()) continue;
            const float d = value - before->second;
            if (std::abs(d) < 5) continue;
            const char* kind = d >= 30 ? "loved" : d > 0 ? "liked" : d <= -30 ? "hated" : "disliked";
            Send(Json{{"companionReact", Json{{"name", name}, {"kind", kind}}}});
            spdlog::info("Companion {} affinity {:.0f} -> {:.0f} ({})", name, before->second, value, kind);
        }
        for (const auto& [name, value] : affinitySeen) now.try_emplace(name, value);
        affinitySeen = std::move(now);
    }
}
}
