#pragma once

namespace RE {
class PlayerCharacter;
}

namespace Scintilla::Plugin {
// Picking loose things up in third person. See GrabCore.h.
enum class Pickup { Normal, Attract, Grab };  // the game's own, flies to the body, or taken by hand
struct GrabOptions {
    Pickup mode = Pickup::Grab;
    bool needFreeHand = false;  // with both hands on a weapon nothing is looted
    double speed = 1.0;  // of the whole motion
    double bend = 1.0;   // of how far the back tips
    double reach = 1.0;         // how far off a thing can be, against the standard
    bool containers = true;     // a hand goes on containers and bodies while they are looked through
};
void ConfigureGrab(const GrabOptions& chosen);
void InstallGrab();
void GrabStep(RE::PlayerCharacter& player, float delta, bool menu);  // once per player update
void ResetGrab();
void GrabContainerMenu();  // the container screen has opened
bool Grabbing();  // by hand: an attracted thing does not count
}
