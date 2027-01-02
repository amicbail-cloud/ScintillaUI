#pragma once
#include "InspectCore.h"
#include <optional>

namespace RE {
class PlayerCharacter;
class TESObjectREFR;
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
    bool containers = true;     // a hand goes on a container or body as things are taken from it
    bool inspect = true;        // the action button held looks a loose item over
    bool inspectHint = true;    // and an item in reach says so
    bool holdGuns = true;       // a gun looked over is held in the hands rather than floated
    Inspect::Stand camera;      // where the camera stands to look
};
void ConfigureGrab(const GrabOptions& chosen);
void InstallGrab();
void GrabStep(RE::PlayerCharacter& player, float delta, bool menu);  // once per player update
void ResetGrab();
void GrabContainerMenu();  // the container screen has opened
// Whether a container or body is near enough for a hand to be laid on it. `offered`: its list is already up.
bool HandCanReach(RE::PlayerCharacter& player, RE::TESObjectREFR& ref, double scale, bool offered);
bool Grabbing();  // by hand: an attracted thing does not count

// Looking a loose item over. See InspectCore.h.
bool Inspecting();         // one is in hand, or on its way there or back
bool ItemOnOffer();        // the action button is being kept for a loose item that can be inspected
bool InspectShowing();     // the overlay is up for its hint
struct InspectView {
    float x = 0, y = 0, z = 0;     // the middle of the item, for the head
    float hx = 0, hy = 0, hz = 0;  // where it is held up, for the camera
    double heading = 0;            // the way they face
    double right = 12;             // the camera stands this far to the right of it
    double blend = 0;              // how far the camera has gone over, 0 to 1
    double zoom = 1;            // of the standard distance
    double back = 96, up = 12;  // the camera this far behind it and above it
    double tilt = 0.21;         // and looking down by this
};
std::optional<InspectView> InspectCamera();
void EndInspect();  // at once, as when a menu opens: put back, and the controller is the game's again
}
