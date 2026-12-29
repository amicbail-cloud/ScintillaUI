#pragma once

namespace RE {
class PlayerCharacter;
}

namespace Scintilla::Plugin {
// Easier activation in third person. See SelectCore.h.
void ConfigureSelect(bool enabled);
void InstallSelect();
void SelectStep(RE::PlayerCharacter& player, float delta, bool menu);  // once per player update
void ResetSelect();
}
