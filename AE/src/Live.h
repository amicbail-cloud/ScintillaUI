#pragma once
#include <optional>
#include <array>
#include "Core.h"
#include "Pipboy.h"
#include <functional>
#include <map>
#include <utility>
#include <vector>
#include <string>
#include <string_view>

namespace RE { class Actor; }

namespace Scintilla::Live {

struct Raw {
    bool valid = false;
    int level = 0;
    float experience = 0;
    int perks = 0;
    bool powerArmor = false;
    bool menuOpen = false;
    float hour = 0;
    float timescale = 20;
    int ammoInInventory = -1;
    float radsValue = 0, radsPermanent = 0;
};

Json ReadFast(Raw& raw);
Json ReadVitals(Raw& raw);
Json ReadSlow(Raw& raw);
Json ReadContext(Raw& raw);
bool IsAds();
bool IsSneaking();
Json ReadEffects(std::string& key, float maxSeconds);
// Harmful effects that have just landed on the player, for the bar effects.
Json ReadStruck();
// Weight, value and stats of the loose item the prompt names; null for anything else.
Json ReadAimed(const std::string& name);
std::string CleanName(std::string name, bool cutPipes);
double Heading();
void ResetCompass();
std::string Untranslate(std::string text);
Json ReadQuests(const Pipboy::Snapshot& pip, double locationRangeMeters = 100);
Json ReadLoot(const std::function<std::string(const char*)>& keyFor, std::string* log);
unsigned PadButtons();  // the buttons held on any connected controller, as XInput numbers them
Json ReadEnemies();
void LogCompassSettings();
std::map<std::string, float> ReadIllnesses(float timescale);
Json ReadLimbStatus(const LimbFractions& limbs);
Json ReadParty(Json* allyMarkers = nullptr);
Json ReadSurvival();
bool NoteSurvivalMessage(const std::string& text);
void ClearSurvivalMessage(const char* need);
std::array<int, 3> SurvivalMessageStages();
void SetSurvivalMessageStages(const std::array<int, 3>& stages);
// The player's carried and most weight, or another actor's.
Json ReadWeight(RE::Actor* who = nullptr);
// The figures only the Diamondback card shows: experience, caps, total resistances and speed.
Json ReadStats(const Raw& raw);
Json ReadTarget(std::uint32_t lastHitId, bool recentHit);
Json ReadStealth(int* raw);
struct HudText {
    bool ok = false;
    bool subtitleShown = false;
    std::string who, line;
    bool tutorialShown = false;
    std::string tutorial;
    std::vector<std::string> messages;
    bool rolloverShown = false;
    std::string rolloverName;
    bool crime = false;
    std::vector<std::pair<std::string, std::string>> keys;
};
struct NativeHudSnapshot {
    HudText text;
    Json crosshair = nullptr;
    Json extras = nullptr;
    Json dialogue = nullptr;
    Json favourites = nullptr;
    bool flashlight = false, hidden = false, visibilityApplied = false;
};
struct NativeHudRequest {
    bool capture = false, gamepad = false;
    bool hideText = false, hideCrosshair = false, hideFlashlight = false;
    bool hideCompass = false;
    bool keepSubtitles = false;
    bool hideExtras = false;
    bool hidePaBattery = false;
    bool dialogue = false;
    bool favourites = false;
    bool favouritesList = false;
};
NativeHudSnapshot LatestNativeHud();
// Just above the thing under the crosshair, as shares of the screen; third person only. Main thread.
std::optional<std::array<double, 2>> PromptPlace();
void RequestNativeHud(NativeHudRequest request);
void ResetNativeHud();
void SetNativeHudLoading(bool loading);
void LogXpSettings();
#if defined(SCINTILLA_AE)
void LogAeSelfCheck(const Json& snapshot, const Pipboy::Snapshot& pip);
#endif
std::string ToUtf8(std::string_view text);
}
