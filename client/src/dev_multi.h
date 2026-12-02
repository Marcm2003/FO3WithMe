#pragma once

// Development only: lets a second Fallout 3 run on the same PC, so one machine can test a host and
// a guest. Fallout3.exe 1.7.0.3 refuses a second copy twice in WinMain (RE-NOTES, "Single
// instance"): CreateMutexA("Fallout3GameMutex") + ERROR_ALREADY_EXISTS shows "There is already an
// instance of Fallout 3 running", then FindWindowA("Fallout3") focuses the other window and exits.
// Both calls go through the executable's import table; this patches those two entries so the
// mutex name gets the process id and the window search finds nothing.
//
// Must run before WinMain reaches the check: FOSE loads plugins first, so FOSEPlugin_Load is in
// time. Only active when the launcher passes --dev-multi (FO3COOP_DEV_MULTI=1).
namespace game {

// True when both import entries were patched.
bool allowSecondInstance();

}  // namespace game
