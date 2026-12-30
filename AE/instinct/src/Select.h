#pragma once
#include <optional>

namespace RE {
class PlayerCharacter;
class NiPoint3;
}

namespace Scintilla::Plugin {
// Easier activation in third person. See SelectCore.h.
struct SelectOptions {
    bool enabled = true;       // the pick is changed at all
    bool skipEmpty = true;     // containers and bodies with nothing to take are not offered
    bool skipClutter = true;   // nor are chairs, beds and junk worth nothing
    bool floatName = true;     // without ScintillaUI, the game's own item name sits over the item
    unsigned next = 0x0004;    // the pad button that steps to the next thing close by; 0 for none
};
void ConfigureSelect(const SelectOptions& chosen);
void InstallSelect();
void SelectStep(RE::PlayerCharacter& player, float delta, bool menu);  // once per player update
void ResetSelect();
// Where the thing named by the prompt is, if there is one.
std::optional<RE::NiPoint3> SelectedPoint(RE::PlayerCharacter& player);
// Someone close by who is talking to the character, as a point to look at.
std::optional<RE::NiPoint3> TalkerPoint(RE::PlayerCharacter& player, float delta);
// Something of interest close by to glance at: bodies and creatures, then good weapons, then caps.
std::optional<RE::NiPoint3> InterestPoint(RE::PlayerCharacter& player, float delta);
}
