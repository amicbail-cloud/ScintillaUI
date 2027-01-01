#pragma once
#include <optional>

namespace RE {
class PlayerCharacter;
class NiPoint3;
class TESObjectREFR;
class Setting;
template <class T> class NiPointer;
}

namespace Scintilla::Plugin {
// Easier activation in third person. See SelectCore.h.
struct SelectOptions {
    bool enabled = true;       // the pick is changed at all
    bool skipEmpty = true;     // containers and bodies with nothing to take are not offered
    bool skipClutter = true;   // nor are chairs, beds and junk worth nothing
    bool floatName = true;     // without ScintillaUI, the game's own item name sits over the item
    unsigned next = 0x0004;    // the pad button that steps to the next thing close by; 0 for none
    bool circles = true;       // a small circle over each thing in sight that can be used
    double circleSize = 1.0;
    double aim = 1.0;          // how roughly the camera may point, against the standard
    // Which kinds are offered without being looked straight at.
    bool items = true, containers = true, bodies = true, people = true, doors = true, furniture = true;
    bool plainView = true;     // what the camera can see well comes before what it can barely see
    bool reachMark = true;     // the mark changes once the hand can get to the thing; shown even without circles
    bool frame = true;         // an outline round the chosen thing
};
void ConfigureSelect(const SelectOptions& chosen);
void InstallSelect();
void SelectStep(RE::PlayerCharacter& player, float delta, bool menu);  // once per player update
void ResetSelect();
void RestorePick();     // puts the game's crosshair reach back, as when a menu opens
void ClearCircles();    // takes every circle down at once, as when a menu opens
bool CirclesShowing();  // the overlay has to stay up while there are any
// One of the game's ini settings by name, such as "fName:Section"; null if it is not found.
RE::Setting* IniSetting(const char* name);
// What the game's prompt names, whether or not the pick is being changed.
RE::NiPointer<RE::TESObjectREFR> PromptTarget();
bool PromptInReach(RE::PlayerCharacter& player);  // the action button has something near to act on
// Loose things further off than this are not offered, so that they can be picked up by hand; 0 for no limit.
void SetSelectReach(double flat);
// Where the thing named by the prompt is, if there is one.
std::optional<RE::NiPoint3> SelectedPoint(RE::PlayerCharacter& player);
// Someone close by who is talking to the character, as a point to look at.
std::optional<RE::NiPoint3> TalkerPoint(RE::PlayerCharacter& player, float delta);
// Something of interest close by to glance at: bodies and creatures, then good weapons, then caps.
std::optional<RE::NiPoint3> InterestPoint(RE::PlayerCharacter& player, float delta);
}
