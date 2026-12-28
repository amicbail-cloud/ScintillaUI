#pragma once
#include "Core.h"

namespace Scintilla::Plugin {
void ConfigureLockOn(const Scintilla::Ini& defaults, const Scintilla::Ini& changes);
void InstallLockOn();
void ResetLockOn();
}
