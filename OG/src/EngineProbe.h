#pragma once
namespace Dosimeter::Pipboy { struct Snapshot; }

namespace Dosimeter::EngineProbe {
void Run(const Pipboy::Snapshot& pip, const char* why);
}
