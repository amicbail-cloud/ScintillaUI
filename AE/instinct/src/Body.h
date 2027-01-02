#pragma once
#include "BodyCore.h"

namespace RE {
class PlayerCharacter;
}

namespace Scintilla::Plugin {
// The shape of the player's body with what is worn, and of the gun in hand, read from their meshes. See BodyCore.h.
using BodyShapes = std::array<Scintilla::Body::Capsule, Scintilla::Body::kParts>;

struct Worn {
    Scintilla::Body::Sizes sizes = Scintilla::Body::kBare;
    std::vector<Scintilla::Body::Vec> gun;  // points over the gun, in the weapon bone's own space; empty if unread
};

// Once per player update. Measures again when what is worn or held changes and the player is standing still.
void BodyStep(RE::PlayerCharacter& player, double dt, bool still);
void ResetBody();
Worn WornNow();                                    // safe from any thread

// The parts with nothing on, where the skeleton has them now: what the meshes are measured against.
void NoteBare(const BodyShapes& bare, std::vector<Scintilla::Body::Limb> limbs);
// What the arms were last kept out of, and the points of what they carry, for drawing.
void NoteShapes(const BodyShapes& shapes, std::vector<Scintilla::Body::Vec> carried);
bool ShownShapes(BodyShapes& shapes, std::vector<Scintilla::Body::Vec>& carried);
}
