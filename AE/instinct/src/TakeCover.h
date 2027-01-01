#pragma once
#include "TakeCoverCore.h"
#include <utility>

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
bool CoverPeeking();        // out to look from cover, leaning or aiming: theirs to turn and aim
bool CoverBlindFire();      // by a corner with a gun and not aiming: the trigger fires round it

// How leaning goes while they are in cover by a corner or behind something low: across as the left stick would give
// it, and the way along the ground that counts as facing.
struct CoverPeek { double x = 0, heading = 0; };
std::optional<CoverPeek> PeekLean();
// The arrow shown in cover: where it belongs, the way along the wall it points, or up for over the top.
struct CoverArrow { double x, y, z, dx, dy; bool over; };
std::optional<CoverArrow> ArrowShown(const RE::PlayerCharacter& player);
std::optional<std::pair<double, double>> CoverCorner();  // the way along the wall to the corner they face, if by one
void ResetTakeCover();      // before a load
}
