#pragma once
#include <string>
#include <vector>

namespace RE {
class ExtraDataList;
}

namespace Scintilla::Mods {
// The legendary effects on an item stack, by name.
std::vector<std::string> LegendaryEffects(const RE::ExtraDataList* extra);
}
