#pragma once
#include <array>
#include <optional>

namespace Scintilla::Plugin {
// Moves the game's own item name over the item, as a share of the screen across and down. Empty puts it back.
void FloatName(const std::optional<std::array<double, 2>>& at);
}
