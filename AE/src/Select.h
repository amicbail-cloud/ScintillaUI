#pragma once
#include <optional>

namespace RE {
class PlayerCharacter;
class NiPoint3;
}

namespace Scintilla::Plugin {
// Easier activation in third person. See SelectCore.h.
void ConfigureSelect(bool enabled);
void InstallSelect();
void SelectStep(RE::PlayerCharacter& player, float delta, bool menu);  // once per player update
void ResetSelect();
// Where the thing named by the prompt is, if there is one.
std::optional<RE::NiPoint3> SelectedPoint(RE::PlayerCharacter& player);
}
