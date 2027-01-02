#pragma once
#include <array>
#include <optional>
#include <vector>

namespace Scintilla::Plugin {
// Moves the game's own item name over the item, as a share of the screen across and down. Empty puts it back.
void FloatName(const std::optional<std::array<double, 2>>& at);

// A circle over a thing in the world. They are drawn by the game's own HUD, in step with the picture, because a
// separate overlay page runs a beat behind it and the circles shook whenever the camera turned.
struct HudMark {
    float x, y, z;  // where the thing is
    float solid;    // 0 to 1
    bool filled;
    bool reach = false;  // the hand can get to it from here
};
using HudPoint = std::array<float, 3>;  // a corner of the chosen thing, in the world
// Replaces what is drawn; none takes them down. `size` is the menu's, 1 for the standard one. `frame` are the corners
// of the thing an outline is to go round.
void GameMarks(std::vector<HudMark> marks, double size, std::vector<HudPoint> frame = {});
bool GameMarksFailed();  // this HUD cannot be drawn on, so the overlay page has to do it
}
