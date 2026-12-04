#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "fo3coop/protocol.h"
#include "overlay.h"
#include "puppets.h"

// Native Fallout 3 UI integrations:
//  1. Pip-Boy DATA -> "Online" 6th tab (hooked natively into MapMenu's MM_Tabline + MM_MainRect
//     via Tile::ReadXML + MapMenu::HandleClick — rendered by Fallout 3 itself on the 3D Pip-Boy CRT).
//  2. Teammate compass pills (instantiated natively from HUDMainMenu's own `compass_npc_icon`
//     template `glow_hud_tick_mark.dds` inside `compass_window`, color-coded by party).
//  3. Spectated teammate dialogue panel (injected natively into HUDMainMenu via hud_dialogue.xml).
class NativeUI {
public:
  struct Options {
    bool questSyncEnabled = true;
    bool showNametags = true;
    bool showDialogueBox = true;
    bool pvpEnabled = false;
  };

  struct PartyView {
    uint8_t mySlot = fo3coop::kNoSlot;
    uint8_t myPartyId = 0;  // 0 = Solo, otherwise leader slot
    uint8_t pendingInviteFrom = fo3coop::kNoSlot;
    std::string pendingInviteName;
    std::map<uint8_t, uint8_t> slotParty;  // slot -> partyId
  };

  struct Actions {
    uint8_t teleportSlot = 0;
    bool partyCreate = false;
    bool partyLeave = false;
    uint8_t partyInviteSlot = 0;
    uint8_t partyKickSlot = 0;
    uint8_t partyAcceptFrom = 0;
    uint8_t partyDeclineFrom = 0;
    bool toggleQuestSync = false;
    bool toggleNametags = false;
    bool toggleDialogueBox = false;
    bool togglePvp = false;
  };

  static bool install();

  // Called once per frame on the game's main thread.
  static void frame(bool active, const std::vector<Puppets::TagInfo>& tags, const PartyView& party, const Options& opts,
                    const Overlay::DialogueBanner& dialogue);

  // True once hud_dialogue.xml has been attached to HUDMainMenu (so Overlay skips its D3D9 fallback).
  static bool hasNativeDialogue();

  // Resets cached native tile pointers when leaving/loading a world.
  static void reset();

  // Consumes all user clicks triggered inside the Pip-Boy DATA -> Online tab.
  static Actions consumeActions();
};
