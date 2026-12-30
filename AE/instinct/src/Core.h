#pragma once
#include <istream>
#include <map>
#include <string>

namespace Scintilla {
using Ini = std::map<std::string, int>;
// The whole-number values in an ini's [Main] section.
Ini ReadMainIni(std::istream& input);
}
