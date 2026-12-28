#pragma once
#include "Core.h"

namespace Scintilla::Plugin {
// The MCM "Testing" page. Configure reads the switches; Tick applies them once a save is in play.
void ConfigureTestTools(const Scintilla::Ini& defaults, const Scintilla::Ini& changes);
void TestToolsTick();
}
