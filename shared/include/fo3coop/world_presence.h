#pragma once
#include <cstdint>

namespace fo3coop {

// Tracks whether the local game is currently in a loaded world (save or new game) rather than at
// the main menu. FOSE 1.3b2 does not reliably deliver kMessage_NewGame after starting a New Game
// (and from the in-game pause menu, kMessage_ExitToMainMenu can arrive after or without NewGame),
// so pollEnteredWorld() provides a guarded fallback once the player has a live parent cell and
// neither the main menu nor a loading screen is active.
class WorldPresence {
public:
  static constexpr uint64_t kDefaultExitGuardMs = 1500;
  static constexpr uint32_t kDefaultExitGuardFrames = 30;

  explicit WorldPresence(uint64_t exitGuardMs = kDefaultExitGuardMs, uint32_t exitGuardFrames = kDefaultExitGuardFrames)
      : exitGuardMs_(exitGuardMs), exitGuardFramesConfig_(exitGuardFrames) {}

  bool worldLoaded() const { return worldLoaded_; }

  void onLoadGame() {
    worldLoaded_ = true;
    exitPending_ = false;
    exitGuardFrames_ = 0;
  }

  void onNewGame() {
    worldLoaded_ = true;
    exitPending_ = false;
    exitGuardFrames_ = 0;
  }

  void onExitToMainMenu(uint64_t nowMs) {
    worldLoaded_ = false;
    exitPending_ = true;
    exitedAtMs_ = nowMs;
    exitGuardFrames_ = exitGuardFramesConfig_;
  }

  // Called once per rendered frame. Returns true on the single frame that transitions from
  // out-of-world to in-world via the New Game fallback (caller should run NewGame resets).
  bool pollEnteredWorld(uint64_t nowMs, bool hasPlayerCell, bool atMainMenu, bool loadingMenu) {
    if (worldLoaded_) return false;
    if (exitPending_) {
      if (exitGuardFrames_ > 0) --exitGuardFrames_;
      if (exitGuardFrames_ > 0 || (nowMs >= exitedAtMs_ && nowMs - exitedAtMs_ < exitGuardMs_)) {
        return false;
      }
    }
    if (!hasPlayerCell || atMainMenu || loadingMenu) return false;
    worldLoaded_ = true;
    exitPending_ = false;
    exitGuardFrames_ = 0;
    return true;
  }

private:
  uint64_t exitGuardMs_;
  uint32_t exitGuardFramesConfig_;
  bool worldLoaded_ = false;
  bool exitPending_ = false;
  uint64_t exitedAtMs_ = 0;
  uint32_t exitGuardFrames_ = 0;
};

}  // namespace fo3coop
