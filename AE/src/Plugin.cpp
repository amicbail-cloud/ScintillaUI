#include "PluginState.h"
#include "TestTools.h"
#include "Transfer.h"

namespace Scintilla::Plugin {
API* api = nullptr;
bool liveStarted = false, liveShown = false;
bool nativeHudActive = false, nativeRestorePending = false;
PluginOptions options;
std::string effectsKey;
float maxEffectSeconds = 2 * 3600.0F;
bool dropMarkers = true;
bool floatingPrompt = true;
bool dialogueBox = true;
bool favouritesWheel = true;
bool nameEffects = true, packIcons = true;
bool favouritesList = false, questHideUnstarted = true;
bool questPanel = true, favouritesRightOnly = true, itemInfo = true;
unsigned hideHudPad = 0x0002;
int hideHudKey = 0, hideHudModifiers = 0;
bool transferMenu = true;
bool statCard = false;
int favouritesSpeed = 25;
std::string dialogueRule = "recommended";
namespace {
std::atomic<bool> tickQueued{false};
std::atomic<bool> mineQueued{false};
Json lastMines = Json::array();
bool lastAds = false, lastSneak = false;
bool pausedSent = false;
Scintilla::Delta delta;
Scintilla::RadiationEvents radiation;
Scintilla::Live::Raw raw;
Clock::time_point lastSlow{}, lastTick{};
Clock::time_point liveStartedAt{};
bool pipNoticeSent = false;
std::atomic<bool> probeRequested{false};
double predHour = -1;
float predScale = 20;
int lastLevel = 0;
float lastExp = 0;
std::map<std::string, std::string> keyCache;
Clock::time_point keyCacheAt{};
std::string lastLootId;
bool lootShowing = false;
bool hudOff = false;
std::map<std::string, float> illnesses;
std::string KeyFor(const char* event) {
    const auto now = Clock::now();
    if (now - keyCacheAt > std::chrono::seconds(2)) { keyCache.clear(); keyCacheAt = now; }
    auto it = keyCache.find(event);
    if (it != keyCache.end()) return it->second;
    char buffer[64] = {};
    std::string key = api && api->GetButtonPrompt(event, buffer, sizeof(buffer)) ? buffer : "";
    keyCache[event] = key;
    return key;
}
Json LootNow() {
    std::string line;
    auto loot = Scintilla::Live::ReadLoot(KeyFor, &line);
    lootShowing = !loot.is_null();
    const auto id = line.substr(0, 8);
    if (id != lastLootId) {
        if (!line.empty()) spdlog::info("Quick loot: {}", line);
        lastLootId = id;
    }
    return loot;
}
Clock::time_point lastEffects{};
std::optional<double> karmaSeen;
std::string targetSeen;
std::size_t targetMutationsSeen = 0;
Clock::time_point lastKarmaChange{};
int lastStealthRaw = -9999;
}
Clock::time_point lastRepEvent{};

namespace {
// Holding the chosen button, or pressing the chosen key, hides the HUD and brings it back. Not while something else is
// using the same buttons: a menu, a conversation, the workshop or a loot list.
void HideHudTick() {
    constexpr auto kHold = std::chrono::milliseconds(600);
    static Clock::time_point since{};
    static bool done = false, keyWas = false;
    const auto* ui = RE::UI::GetSingleton();
    bool busy = BlockingMenu() || lootShowing || !ui;
    for (const char* name : {"DialogueMenu", "WorkshopMenu", "VATSMenu", "FavoritesMenu"})
        busy = busy || (ui && ui->GetMenuOpen(RE::BSFixedString(name)));
    bool toggle = false;
    if (!busy && hideHudPad && (Scintilla::Live::PadButtons() & hideHudPad)) {
        const auto now = Clock::now();
        if (since == Clock::time_point{}) since = now;
        else if (!done && now - since >= kHold) toggle = done = true;
    } else {
        since = {};
        done = false;
    }
    DWORD front = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &front);
    const auto held = [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
    const bool key = hideHudKey > 0 && front == GetCurrentProcessId() && held(hideHudKey) &&
        (!(hideHudModifiers & 1) || held(VK_SHIFT)) && (!(hideHudModifiers & 2) || held(VK_CONTROL)) &&
        (!(hideHudModifiers & 4) || held(VK_MENU));
    if (key && !keyWas && !busy) toggle = !toggle;
    keyWas = key;
    // With the button set to nothing there must still be a way back.
    if (hudOff && !hideHudPad && hideHudKey <= 0) toggle = true;
    if (!toggle) return;
    hudOff = !hudOff;
    Send(Json{{"hudOff", hudOff}});
    spdlog::info("HUD: {}", hudOff ? "hidden" : "shown again");
}
}

// Wasteland Instinct asks this, so its circles go away with the rest of the HUD.
extern "C" __declspec(dllexport) bool ScintillaHudHidden() { return hudOff; }

void StopLive() {
    hudOff = false;
    lootShowing = false;
    Scintilla::Live::ResetNativeHud();
    Scintilla::EngineQuests::Reset();
    liveStarted = false;
    liveShown = false;
    delta.Clear();
    ResetHitEvents();
    Scintilla::Mods::ResetSession();
    Scintilla::Mines::Reset();
    lastMines = Json::array();
    Scintilla::Live::ResetCompass();
    localFactionSeen.reset();
    localFactionBaseline = false;
    affinitySeen.clear();
    karmaSeen.reset();
    targetSeen.clear();
    targetMutationsSeen = 0;
}

namespace {
void PumpMines() {
    std::vector<std::string> exploded;
    Json list = Scintilla::Mines::Read(&exploded);
    Json message = Json::object();
    if (list != lastMines) {
        lastMines = list;
        message["mines"] = std::move(list);
    }
    if (!exploded.empty()) message["mineExploded"] = exploded.size() == 1 ? Json(exploded.front()) : Json(exploded);
    if (!message.empty()) Send(message);
}

double HourGap(double a, double b) {
    double d = std::fmod(a - b, 24.0);
    if (d > 12) d -= 24;
    if (d < -12) d += 24;
    return d;
}

Scintilla::Pipboy::Snapshot QuestData() {
#if defined(SCINTILLA_AE)
    if (!Scintilla::AE::Enabled("bCompass") || !Scintilla::AE::Enabled("bEngineQuests"))
        return Scintilla::Pipboy::Latest();
#endif
    if (options.engineQuests) {
        static Scintilla::Pipboy::Snapshot cached;
        static Clock::time_point cachedAt{};
        const auto now = Clock::now();
        if (!cached.connected || now - cachedAt > std::chrono::milliseconds(200)) {
            cached = Scintilla::EngineQuests::Read();
            cachedAt = now;
        }
        if (cached.connected) return cached;
    }
    return Scintilla::Pipboy::Latest();
}

void LiveTick() {
    Scintilla::QuickLootFirst::Maintain();
    const auto now = Clock::now();
    const bool blocked = BlockingMenu();
    if (!liveStarted) {
#if defined(SCINTILLA_AE)
        Scintilla::AE::ResetObservations();
#endif
        auto snap = Scintilla::Live::ReadSlow(raw);
        if (!raw.valid) return;
        snap.update(Scintilla::Live::ReadFast(raw));
        snap.update(Scintilla::Live::ReadVitals(raw));
        snap["loot"] = LootNow();
        Json startAllies = Json::array();
        snap["party"] = Scintilla::Live::ReadParty(&startAllies);
        snap.update(Scintilla::Live::ReadSurvival());
        snap["weight"] = Scintilla::Live::ReadWeight();
        if (statCard) snap["stats"] = Scintilla::Live::ReadStats(raw);
        snap["target"] = Scintilla::Live::ReadTarget(lastHitId.load(), NowMs() - lastHitAt.load() < 6000);
        snap["stealth"] = Scintilla::Live::ReadStealth(nullptr);
        questBaseline = false;
        const auto pip = QuestData();
        snap.update(Scintilla::Live::ReadQuests(pip, options.locationMeters));
        auto enemies = Scintilla::Live::ReadEnemies();
        const int enemyCount = static_cast<int>(enemies.size());
        for (auto& enemy : enemies) snap["markers"].push_back(std::move(enemy));
        for (auto& ally : startAllies) snap["markers"].push_back(std::move(ally));
        ModFields(snap, pip, enemyCount);
        Scintilla::Mods::ReputationEvents();
        for (const auto& m : snap["party"])
            if (m.contains("affinity") && m["affinity"].is_number()) affinitySeen[m.value("name", std::string{})] = m["affinity"].get<float>();
        if (snap.contains("karma")) karmaSeen = snap["karma"].value("value", 0.0);
        delta.Clear();
        delta.Changes(snap);
        snap["effects"] = Scintilla::Live::ReadEffects(effectsKey, maxEffectSeconds);
        lastEffects = now;
        snap["snapshot"] = true;
        snap["paused"] = raw.menuOpen;
        snap["time"] = Json{{"hour", std::round(raw.hour * 1000) / 1000}, {"timescale", raw.timescale}};
        snap["mines"] = Json::array();
        lastMines = Json::array();
        Send(Json{{"reset", true}});
        hudOff = false;
        Send(Json{{"hudOff", false}});
        if (localFactionSeen) {
            Json status;
            if (Scintilla::Mods::LocalFaction(&status)) Send(Json{{"reputation", status}});
        }
#if defined(SCINTILLA_AE)
        Scintilla::Live::LogAeSelfCheck(snap, pip);
#endif
        Send(snap);
        illnesses = Scintilla::Live::ReadIllnesses(raw.timescale);
        for (const auto& [id, left] : illnesses) {
            Json ill{{"id", id}, {"quiet", true}};
            if (left >= 0) ill["hoursLeft"] = std::round(left * 10) / 10;
            Send(Json{{"illness", ill}});
            spdlog::info("Illness on load: {} ({:.1f} game hours left)", id, left);
        }
        predHour = raw.hour;
        predScale = raw.timescale;
        pausedSent = raw.menuOpen;
        lastLevel = raw.level;
        lastExp = raw.experience;
        radiation.Reset(snap.value("rads", 0), now);
        spdlog::info("Radiation baseline: Value {:.3f}, Permanent {:.3f}, HUD {}",
                     raw.radsValue, raw.radsPermanent, snap.value("rads", 0));
        lastSlow = lastTick = now;
        liveStarted = true;
        liveStartedAt = now;
        liveShown = false;
        SetSuppressed(!raw.powerArmor, QuestData().connected);
        spdlog::info("Live HUD started: level {}, experience {:.1f} -> xp {:.3f}, perks {}, ammo in inventory {}, clip {}/{}",
                     raw.level, raw.experience, snap.value("xp", 0.0), raw.perks, raw.ammoInInventory,
                     snap.value("clip", 0), snap.value("clipMax", 0));
    }
    if (liveShown == blocked) {
        liveShown = !blocked;
        if (liveShown) api->Show(g_view); else api->Hide(g_view);
    }
    if (blocked && now - lastTick < std::chrono::milliseconds(250)) return;

    const double dt = std::chrono::duration<double>(now - lastTick).count();
    lastTick = now;
    if (!raw.menuOpen && predHour >= 0) predHour = std::fmod(predHour + dt * predScale / 3600.0, 24.0);

    Json current = Scintilla::Live::ReadVitals(raw);
    const bool slow = now - lastSlow >= std::chrono::milliseconds(250);
    if (slow) {
        current.update(Scintilla::Live::ReadSlow(raw));
        const auto pip = QuestData();
        current.update(Scintilla::Live::ReadQuests(pip, options.locationMeters));
        auto enemies = Scintilla::Live::ReadEnemies();
        const int enemyCount = static_cast<int>(enemies.size());
        for (auto& enemy : enemies) current["markers"].push_back(std::move(enemy));
        Json allies = Json::array();
        current["party"] = Scintilla::Live::ReadParty(&allies);
        for (auto& ally : allies) current["markers"].push_back(std::move(ally));
        static Clock::time_point lastCompare{};
        if (options.engineQuests && now - liveStartedAt > std::chrono::seconds(10) && now - lastCompare > std::chrono::seconds(15)) {
            lastCompare = now;
            if (const auto feed = Scintilla::Pipboy::Latest(); feed.connected) Scintilla::EngineQuests::Compare(pip, feed);
        }
        if (!pipNoticeSent && !pip.connected && now - liveStartedAt > std::chrono::seconds(20)
#if defined(SCINTILLA_AE)
            && Scintilla::AE::Enabled("bPipboyFeed")
#endif
        ) {
            pipNoticeSent = true;
#if defined(SCINTILLA_AE)
            const char* sub = "AE needs the Pip-Boy Companion App Enabler (AE) mod for quest and location markers";
#else
            const char* sub = "Turn on Settings > Gameplay > Pip-Boy App for quest and location markers";
#endif
            Send(Json{{"notify", Json{{"text", "Compass markers unavailable"}, {"sub", sub}, {"kind", "bad"}, {"ms", 15000}}}});
            spdlog::warn("Pip-Boy feed still unreachable 20 s after the HUD started; showed the compass notice");
        }
        ModFields(current, pip, enemyCount);
        for (auto& m : Scintilla::Mods::LegendaryLootEvents(dropMarkers)) Send(m);
        ModEvents(current);
        current.update(Scintilla::Live::ReadSurvival());
        current["weight"] = Scintilla::Live::ReadWeight();
        if (statCard) current["stats"] = Scintilla::Live::ReadStats(raw);
        int stealthRaw = 0;
        current["stealth"] = Scintilla::Live::ReadStealth(&stealthRaw);
        if (current["stealth"].value("sneaking", false) && std::abs(stealthRaw - lastStealthRaw) >= 10) {
            spdlog::debug("Detection level against player: {}", stealthRaw);
            lastStealthRaw = stealthRaw;
        }
        lastSlow = now;
    }
    current.update(Scintilla::Live::ReadFast(raw));
    if (!raw.valid) return;
    const bool ads = Scintilla::Live::IsAds(), sneak = Scintilla::Live::IsSneaking();
    if (!slow && ads != lastAds) {
        if (auto context = Scintilla::Live::ReadContext(raw); !context.is_null()) current["context"] = std::move(context);
    }
    if (!slow && sneak != lastSneak) current["stealth"] = Scintilla::Live::ReadStealth(nullptr);
    lastAds = ads;
    lastSneak = sneak;
    PumpMines();
    current["loot"] = LootNow();
    current["target"] = Scintilla::Live::ReadTarget(lastHitId.load(), NowMs() - lastHitAt.load() < 6000);
    const auto nativeHud = Scintilla::Live::LatestNativeHud();
    current["crosshair"] = nativeHud.crosshair;
    current["flashlight"] = nativeHud.flashlight;
    Json feedLines = Json::object();
    HudTextFields(current, feedLines, nativeHud.text);
    // Stand-ins only speak while the original they replace is hidden.
    const bool standingIn = options.hideVanilla && options.hideWidgets && liveShown;
    AddHitEvents(current, standingIn && !raw.powerArmor);
    if (nativeHud.extras.is_object()) {
        Json extras = nativeHud.extras;
        // In power armour the original HUD is back, so only the fusion core warning is ours.
        if (!standingIn || raw.powerArmor) extras.update(Json{{"crit", nullptr}, {"threats", Json::array()}, {"perk", nullptr}});
        if (!standingIn || !raw.powerArmor) extras["fusionLow"] = false;
        current.update(extras);
    }
    // Ours stands in for the dialogue list only once it has been read.
    const bool ownDialogue = dialogueBox && options.hideVanilla && liveShown && nativeHud.dialogue.is_object();
    current["dialogue"] = nullptr;
    if (ownDialogue) {
        Json dialogue = nativeHud.dialogue;
        // The spoken line is drawn in our box, because the view hides its own subtitle area while someone talks.
        dialogue["line"] = nativeHud.text.subtitleShown ? nativeHud.text.line : std::string{};
        dialogue["lineWho"] = nativeHud.text.subtitleShown ? nativeHud.text.who : std::string{};
        static std::string lastSub;
        const auto sub = std::format("subtitle shown {} line {} chars, speaker '{}'", nativeHud.text.subtitleShown, nativeHud.text.line.size(), nativeHud.text.who);
        if (sub != lastSub) { lastSub = sub; spdlog::info("Dialogue {}", sub); }
        current["dialogue"] = std::move(dialogue);
    }
    // Likewise the favourites wheel: ours appears once the game's list has been read.
    current["favourites"] = favouritesWheel && options.hideVanilla && liveShown && nativeHud.favourites.is_object() ? nativeHud.favourites : Json(nullptr);
    Json message = delta.Changes(current);
    if (message.contains("limbs") && current.contains("limbStatus")) message["limbStatus"] = current["limbStatus"];
    if (feedLines.contains("notify") && !message.contains("notify")) message["notify"] = feedLines["notify"];
    if (message.contains("karma") && message["karma"].is_object()) {
        const double value = message["karma"].value("value", 0.0);
        if (karmaSeen && std::abs(value - *karmaSeen) >= 1) {
            message["karma"]["change"] = std::lround(value - *karmaSeen);
            lastKarmaChange = Clock::now();
        }
        karmaSeen = value;
    }
    if (current.contains("target")) {
        const auto& t = current["target"];
        const std::string name = t.is_object() ? t.value("name", std::string{}) : std::string{};
        const std::size_t count = t.is_object() && t.contains("mutations") ? t["mutations"].size() : 0;
        if (!name.empty() && name == targetSeen && count > targetMutationsSeen)
            message["targetMutated"] = t["mutations"].back();
        if (!name.empty() || t.is_null()) { targetSeen = name; targetMutationsSeen = count; }
    }
    if (slow) {
        if (current.contains("rads")) {
            const auto exposure = radiation.Update(current["rads"].get<int>(), now);
            if (!exposure.empty()) {
                message.update(exposure);
                spdlog::info("Radiation exposure: Value {:.3f}, Permanent {:.3f}, HUD {}, gain {}",
                             raw.radsValue, raw.radsPermanent, current["rads"].get<int>(), exposure["radsGain"].get<int>());
            }
        }
        if (raw.menuOpen != pausedSent) {
            message["paused"] = raw.menuOpen;
            pausedSent = raw.menuOpen;
        }
        if (std::abs(HourGap(raw.hour, predHour)) > 0.035 || std::abs(raw.timescale - predScale) > 0.01F) {
            message["time"] = Json{{"hour", std::round(raw.hour * 1000) / 1000}, {"timescale", raw.timescale}};
            predHour = raw.hour;
            predScale = raw.timescale;
        }
        if (raw.level != lastLevel || std::abs(raw.experience - lastExp) >= 1.0F) {
            message.update(Scintilla::ProgressEvents(lastLevel, lastExp, raw.level, raw.experience));
            spdlog::debug("XP: level {} -> {}, experience {:.1f} -> {:.1f}", lastLevel, raw.level, lastExp, raw.experience);
            lastLevel = raw.level;
            lastExp = raw.experience;
        }
        std::string key;
        auto effects = Scintilla::Live::ReadEffects(key, maxEffectSeconds);
        for (const auto& e : effects) {
            const auto kind = e.value("kind", std::string{});
            const auto id = e.value("id", std::string{});
            if (effectsKey.find(id) != std::string::npos) continue;
            if (kind == "food") Scintilla::Live::ClearSurvivalMessage("food");
            if (kind == "drink") Scintilla::Live::ClearSurvivalMessage("water");
        }
        if (auto struck = Scintilla::Live::ReadStruck(); !struck.empty()) message["struck"] = std::move(struck);
        if (key != effectsKey || now - lastEffects >= std::chrono::seconds(5)) {
            message["effects"] = std::move(effects);
            effectsKey = key;
            lastEffects = now;
        }
        const auto now_ill = Scintilla::Live::ReadIllnesses(raw.timescale);
        for (const auto& [id, left] : now_ill) {
            if (illnesses.contains(id)) continue;
            Json ill{{"id", id}};
            if (left >= 0) ill["hoursLeft"] = std::round(left * 10) / 10;
            Send(Json{{"illness", ill}});
            spdlog::info("Illness caught: {} ({:.1f} game hours left)", id, left);
        }
        for (const auto& [id, left] : illnesses)
            if (!now_ill.contains(id)) { Send(Json{{"cure", id}}); spdlog::info("Illness cured: {}", id); }
        illnesses = now_ill;
        const auto pip = QuestData();
        QuestEvents(pip, message);
        SetSuppressed(!raw.powerArmor, pip.connected);
    }
    if (!message.empty()) Send(message);
    const bool hide = options.hideVanilla && !raw.powerArmor;
    auto* uiNow = RE::UI::GetSingleton();
    const bool dialogueOpen = uiNow && uiNow->GetMenuOpen(RE::BSFixedString("DialogueMenu"));
    Scintilla::Live::RequestNativeHud({true, api && api->IsUsingGamepad(), hide && options.hideText,
                                    hide && options.hideCrosshair && liveShown, hide && options.hideFlashlight && liveShown,
                                    hide && options.hideWidgets && !((options.keepWidgetMask >> 4) & 1),
                                    Scintilla::KeepGameSubtitles(dialogueOpen, dialogueRule),
                                    hide && options.hideWidgets && liveShown,
                                    options.hideVanilla && options.hideWidgets && liveShown,
                                    dialogueBox && options.hideVanilla && liveShown,
                                    favouritesWheel && options.hideVanilla && liveShown,
                                    favouritesList});
    nativeHudActive = true;
    nativeRestorePending = false;
}

void Tick() {
    if (!session || !options.live || displaying || !domReady) {
        if (nativeHudActive) RestoreNativeHud();
        if (nativeRestorePending) {
            if (Scintilla::Live::LatestNativeHud().visibilityApplied) nativeRestorePending = false;
            else Scintilla::Live::RequestNativeHud({});
        }
    }
    const bool capture = dataReady && session && options.live && !displaying && domReady && ViewValid();
    Scintilla::Mods::SetEventCapture(capture);
    Scintilla::Mines::SetEventCapture(capture);
    if (!dataReady) return;
    if (const auto* screens = RE::UI::GetSingleton()) {
        const bool loading = screens->GetMenuOpen(RE::BSFixedString("LoadingMenu")) || screens->GetMenuOpen(RE::BSFixedString("FaderMenu"));
        if (screens->GetMenuOpen(RE::BSFixedString("MainMenu")) || !options.live || !options.hideVanilla) hudCurtain.Drop();
        else hudCurtain.Update(Clock::now(), loading, liveShown && nativeHudActive);
    }
    TransferTick();
    SlowTimeTick();
    AutoTestTick();
    if (!ViewValid()) {
        displaying = false;
        replay.Stop();
        domReady = false;
        CreateView();
        return;
    }
    if (!domReady) return;
    const auto* ui = RE::UI::GetSingleton();
    if (ui && ui->GetMenuOpen(RE::BSFixedString("MainMenu")) && session) EndSession();
    if (settingsDirty) SendSettings();
    if (toggleRequested.exchange(false)) ToggleReplay();
    if (!session) return;
    TestToolsTick();
    if (probeRequested.exchange(false) && liveStarted && options.engineProbe)
        Scintilla::EngineProbe::Run(Scintilla::Pipboy::Latest(), "Ctrl+F11");
    if (!displaying) {
        if (options.live) {
            LiveTick();
            if (liveStarted) HideHudTick();
        }
        return;
    }
    const bool blocked = BlockingMenu();
    if (blocked != realMenuPaused) {
        realMenuPaused = blocked;
        Send(Json{{"paused", blocked || replayPaused}});
        if (blocked) api->Hide(g_view); else api->Show(g_view);
    }
    if (blocked) return;
    if (auto message = replay.Next(Clock::now())) {
        if (message->contains("paused") && (*message)["paused"].is_boolean()) replayPaused = (*message)["paused"];
        Send(*message);
        if (!replay.Active()) spdlog::info("Replay complete; Ctrl+F10 hides the preview");
    }
}
}

namespace {
void MineTick() {
    if (!session || !options.live || displaying || !domReady || !liveStarted || !liveShown || !ViewValid()) return;
    auto* ui = RE::UI::GetSingleton();
    if (ui && (ui->GetMenuOpen(RE::BSFixedString("LoadingMenu")) || ui->GetMenuOpen(RE::BSFixedString("FaderMenu")))) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !player->GetParentCell()) return;
    PumpMines();
}

struct TickPerf {
    Clock::time_point windowStart{}, lastEnd{};
    int ticks = 0;
    double sumMs = 0, maxMs = 0, maxGapMs = 0;
};
TickPerf tickPerf;

void SamplePerf(Clock::time_point begin, Clock::time_point end) {
    auto& p = tickPerf;
    const auto ms = [](Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); };
    if (p.windowStart == Clock::time_point{}) p.windowStart = end;
    if (p.lastEnd != Clock::time_point{}) p.maxGapMs = std::max(p.maxGapMs, ms(begin - p.lastEnd));
    p.lastEnd = end;
    const double spent = ms(end - begin);
    ++p.ticks;
    p.sumMs += spent;
    p.maxMs = std::max(p.maxMs, spent);
    if (end - p.windowStart < std::chrono::seconds(5)) return;
    spdlog::info("Perf: {} ticks, tick mean {:.2f} ms max {:.2f} ms, longest gap between ticks {:.1f} ms, {} sends {} KB, send mean {:.2f} ms max {:.2f} ms, mines {}",
                 p.ticks, p.sumMs / std::max(1, p.ticks), p.maxMs, p.maxGapMs, perfSends, perfBytes / 1024,
                 perfSendMs / std::max<std::size_t>(1, perfSends), perfSendMaxMs, Scintilla::Mines::Active() ? "active" : "idle");
    p = TickPerf{};
    p.windowStart = end;
    perfSends = 0;
    perfBytes = 0;
    perfSendMs = perfSendMaxMs = 0;
}
}

void Poll(std::stop_token stop) {
    bool wasDown = false, probeWasDown = false;
    Clock::time_point lastFull{};
    timeBeginPeriod(1);
    while (!stop.stop_requested()) {
        const bool minesActive = Scintilla::Mines::Active();
        std::this_thread::sleep_for(std::chrono::milliseconds(minesActive ? 5 : 20));
        if (stop.stop_requested()) break;
        if (minesActive && !mineQueued.exchange(true)) {
            const auto epoch = generation.load();
            if (!Queue([epoch] {
                Guard([epoch] { if (epoch == generation.load()) MineTick(); });
                mineQueued.store(false);
            })) mineQueued.store(false);
        }
        const auto polled = Clock::now();
        if (polled - lastFull < std::chrono::milliseconds(19)) continue;
        lastFull = polled;
        DWORD foregroundPID = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &foregroundPID);
        const bool down = foregroundPID == GetCurrentProcessId() &&
                          (GetAsyncKeyState(VK_CONTROL) & 0x8000) && (GetAsyncKeyState(VK_F10) & 0x8000);
        if (down && !wasDown) toggleRequested.store(true);
        wasDown = down;
        const bool probeDown = foregroundPID == GetCurrentProcessId() &&
                               (GetAsyncKeyState(VK_CONTROL) & 0x8000) && (GetAsyncKeyState(VK_F11) & 0x8000);
        if (probeDown && !probeWasDown) probeRequested.store(true);
        probeWasDown = probeDown;
        Scintilla::QuickLootFirst::Update(foregroundPID == GetCurrentProcessId());
        if (!tickQueued.exchange(true)) {
            const auto epoch = generation.load();
            if (!Queue([epoch] {
                Guard([epoch] {
                    if (epoch != generation.load()) return;
                    const auto begin = Clock::now();
                    Tick();
                    if (options.perfLog) SamplePerf(begin, Clock::now());
                });
                tickQueued.store(false);
            })) tickQueued.store(false);
        }
    }
    timeEndPeriod(1);
}
}

namespace {
constexpr std::uint32_t kCoSaveId = 0x53434E54;   // "SCNT"
constexpr std::uint32_t kSurvivalRecord = 0x53555256;
constexpr std::uint32_t kSurvivalVersion = 1;
void F4SEAPI OnCoSaveRevert(const F4SE::SerializationInterface*) {
    Scintilla::Live::SetSurvivalMessageStages({-1, -1, -1});
}
void F4SEAPI OnCoSaveSave(const F4SE::SerializationInterface* serialization) {
    const auto stages = Scintilla::Live::SurvivalMessageStages();
    const std::int32_t data[3] = {stages[0], stages[1], stages[2]};
    if (!serialization->WriteRecord(kSurvivalRecord, kSurvivalVersion, data, sizeof(data)))
        spdlog::warn("Co-save: could not write survival stages");
}
void F4SEAPI OnCoSaveLoad(const F4SE::SerializationInterface* serialization) {
    std::uint32_t type = 0, version = 0, length = 0;
    while (serialization->GetNextRecordInfo(type, version, length)) {
        if (type != kSurvivalRecord || version != kSurvivalVersion || length != 3 * sizeof(std::int32_t)) continue;
        std::int32_t data[3] = {-1, -1, -1};
        if (serialization->ReadRecordData(data, sizeof(data)) != sizeof(data)) continue;
        Scintilla::Live::SetSurvivalMessageStages({data[0], data[1], data[2]});
        const auto stages = Scintilla::Live::SurvivalMessageStages();
        spdlog::info("Co-save: survival message stages restored (food {}, water {}, rest {})", stages[0], stages[1], stages[2]);
    }
}
}

extern "C" __declspec(dllexport) constinit auto F4SEPlugin_Version = []() noexcept {
    F4SE::PluginVersionData version{};
#if defined(SCINTILLA_AE)
    version.PluginVersion({1, 0, 0, 0});
#else
    version.PluginVersion({1, 0, 0, 0});
#endif
    version.PluginName("ScintillaUI");
    version.AuthorName("ScintillaUI");
    version.UsesAddressLibrary(true);
    version.UsesSigScanning(false);
    version.HasNoStructUse(false);
#if defined(SCINTILLA_AE)
    version.IsLayoutDependent(false);
    version.CompatibleVersions({F4SE::RUNTIME_1_11_240});
    version.MinimumRequiredXSEVersion({0, 7, 9, 0});
#else
    version.IsLayoutDependent(true);
    version.CompatibleVersions({F4SE::RUNTIME_1_10_163, F4SE::RUNTIME_1_10_984});
#endif
    return version;
}();

extern "C" __declspec(dllexport) bool F4SEAPI F4SEPlugin_Query(
    const F4SE::QueryInterface* f4se, F4SE::PluginInfo* info) {
    if (!f4se || !info) return false;
    info->infoVersion = F4SE::PluginInfo::kVersion;
    info->name = "ScintillaUI";
    info->version = 4;
#if defined(SCINTILLA_AE)
    return !f4se->IsEditor() && Scintilla::AE::RuntimeAllowed(f4se->RuntimeVersion());
#else
    return !f4se->IsEditor() && (f4se->RuntimeVersion() == F4SE::RUNTIME_1_10_163 || f4se->RuntimeVersion() == F4SE::RUNTIME_1_10_984);
#endif
}

extern "C" __declspec(dllexport) bool F4SEAPI F4SEPlugin_Load(const F4SE::LoadInterface* f4se) {
#if defined(SCINTILLA_AE)
    if (!f4se || f4se->IsEditor()) return false;
#else
    if (!f4se || f4se->IsEditor() || (f4se->RuntimeVersion() != F4SE::RUNTIME_1_10_163 && f4se->RuntimeVersion() != F4SE::RUNTIME_1_10_984)) return false;
#endif
    try {
        std::filesystem::create_directories("Data/F4SE/Plugins/ScintillaUI");
        auto logger = spdlog::rotating_logger_mt("ScintillaUI", "Data/F4SE/Plugins/ScintillaUI.log", 2 * 1024 * 1024, 2);
        logger->set_level(spdlog::level::debug);
        logger->flush_on(spdlog::level::debug);
        spdlog::set_default_logger(logger);
#if defined(SCINTILLA_AE)
        if (!Scintilla::AE::RuntimeAllowed(f4se->RuntimeVersion())) {
            spdlog::error("unsupported runtime {}: AE experimental requires 1.11.240.0; staying inert", f4se->RuntimeVersion().string());
            return false;
        }
        Scintilla::AE::runtime = f4se->RuntimeVersion().string();
        Scintilla::AE::f4seVersion = f4se->F4SEVersion().string();
        Scintilla::AE::Initialize();
#endif
        F4SE::Init(f4se, false);
#if !defined(SCINTILLA_AE)
        Scintilla::Transfer::UseWideStackIndices(f4se->RuntimeVersion() == F4SE::RUNTIME_1_10_984);
#endif
        const auto* messaging = F4SE::GetMessagingInterface();
        if (!messaging || !messaging->RegisterListener(Scintilla::Plugin::HandleMessage)) return false;
        if (const auto* serialization = F4SE::GetSerializationInterface()) {
            serialization->SetUniqueID(kCoSaveId);
            serialization->SetRevertCallback(OnCoSaveRevert);
            serialization->SetSaveCallback(OnCoSaveSave);
            serialization->SetLoadCallback(OnCoSaveLoad);
        } else spdlog::warn("Co-save unavailable: survival stages from game messages will not survive a save load");
#if defined(SCINTILLA_AE)
        spdlog::info("ScintillaUI 1.0.0-ae1 EXPERIMENTAL built for AE 1.11.240; in-game behavior UNVERIFIED");
#else
        if (f4se->RuntimeVersion() == F4SE::RUNTIME_1_10_984) spdlog::info("ScintillaUI 1.0.0 loaded for NG 1.10.984; live HUD");
        else spdlog::info("ScintillaUI 1.0.0 loaded for OG 1.10.163; live HUD");
#endif
        return true;
    } catch (const std::exception& e) {
        OutputDebugStringA(e.what());
        return false;
    }
}
