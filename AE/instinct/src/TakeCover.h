#pragma once
#include "TakeCoverCore.h"

namespace RE {
class PlayerCharacter;
namespace BSScript {
class IVirtualMachine;
}
}

namespace Scintilla::Plugin {
// Cover using the game's own cover animations. See TakeCoverCore.h.
void KeepScriptMachine(RE::BSScript::IVirtualMachine* machine);  // the game's script machine, which swaps animation sets
RE::BSScript::IVirtualMachine* ScriptMachine();
void ConfigureTakeCover(bool enabled, int facing);
void TakeCoverDataReady();  // notes whether the player carries their own animation tag, before anything here can
void TakeCoverLoaded();     // after a load: makes sure the tag is where it was
// Once per player update. swapButton is the pad's shoulder swap button, which also turns them in cover.
void TakeCoverStep(RE::PlayerCharacter& player, float delta, bool menu, unsigned swapButton);
std::optional<Scintilla::TakeCover::Wall> CoverWall();  // the wall, while they are in cover against it
bool InCover();             // from the swap of animation sets to the swap back
void ResetTakeCover();      // before a load
}
