#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "puppets.h"

// Direct3D 9 HUD & Settings overlay hooked into NiDX9Renderer::Do_EndFrame (backbuffer only).
// Draws:
//   - Floating 3D nametags (+ distance + "TALKING" badge) anchored above each teammate's head bone
//   - Live spectated NPC dialogue subtitle box (NPC lines + teammate replies)
//   - Integrated Display Settings (Settings -> Display) graphical enhancements toggle
// (The bottom-left compass pill and Pip-Boy DATA -> Online tab are rendered natively by NativeUI.)
class Overlay {
public:
  struct DialogueLine {
    bool isPlayer = false;  // false = NPC, true = remote player
    std::string speaker;
    std::string text;
  };

  struct DialogueBanner {
    bool active = false;
    std::string playerName;
    std::string npcName;
    std::vector<DialogueLine> lines;  // newest last (up to 4 shown)
  };

  struct PendingActions {
    bool toggleVisuals = false;
    void* gameHwnd = nullptr;
  };

  static bool install();
  static void shutdown();

  // Called once per game frame from the main thread with the latest snapshot to render.
  static void update(bool inWorldLive, bool showNametags, bool showDialogueBox, std::vector<Puppets::TagInfo> tags,
                     DialogueBanner dialogue);

  // Consumes and clears user-triggered actions from the integrated Display Settings menu.
  static PendingActions consumeActions();
};
