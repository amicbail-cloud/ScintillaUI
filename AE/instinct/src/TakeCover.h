#pragma once
#include <optional>

namespace RE {
class PlayerCharacter;
}

namespace Scintilla::Plugin {
// Cover: a tap of the lean button puts their back to the nearest wall or object. Left and right turn which way they
// face, holding lean peeks round a corner or over a low top, and pushing away from the wall leaves. See CoverCore.h.
struct CoverInput {
    double x = 0, y = 0;  // left stick or WASD
    bool holding = false, aim = false, fire = false;
};
struct CoverShift { double x = 0, y = 0, tilt = 0; };  // world units, and a sideways tilt of the body
struct CoverView { int side = 1; double blend = 0, offset = 0; };

void TakeCoverTap(RE::PlayerCharacter& player);
void TakeCoverStep(RE::PlayerCharacter& player, double dt, const CoverInput& input);
void DropCover(RE::PlayerCharacter& player, const char* why);  // at once, stance put back
bool InCover();
bool CoverPinned();   // in cover and not peeking: they are held where they are
bool CoverPeeking();  // out to shoot
double CoverYaw();    // the heading that puts their back to the wall
int CoverSide();      // which way they face, -1 left, 1 right
std::optional<CoverShift> CoverBody();
std::optional<CoverView> CoverCamera();  // while leaning round a corner
void ResetTakeCover();
}
