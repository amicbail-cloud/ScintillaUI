#pragma once
// Wasteland's own menu: an HTML page over the paused game, opened from a button in MCM.
namespace Scintilla::Plugin {
bool RegisterMenuButton();  // gives MCM's button something to call; on plugin load
void LoadTuning();          // the hit chance figures saved by the menu
void CloseMenu();           // keeps what was changed
}
