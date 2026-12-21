#pragma once
namespace Scintilla::Pipboy { struct Snapshot; }

namespace Scintilla::EngineProbe {
void Run(const Pipboy::Snapshot& pip, const char* why);
}
