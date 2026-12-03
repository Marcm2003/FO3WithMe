#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "fo3coop/protocol.h"
#include "overlay.h"

// Shared / spectated NPC dialogue + busy lock.
//
// - One player can talk to an NPC at a time: if a teammate is already talking to an NPC and you
//   try to open dialogue with them, opening is blocked and a notification says the NPC is busy.
// - While a player talks to an NPC, both the NPC's spoken lines (speaker=0) and the player's
//   selected responses (speaker=1) are streamed to teammates, who see the puppet talking to the
//   NPC and read the live conversation in the overlay.
class Dialogue {
public:
  using SendTalkFn = std::function<void(const fo3coop::Talk&)>;
  using NameLookupFn = std::function<std::string(uint8_t slot)>;
  using PuppetTalkFn = std::function<void(uint8_t slot, uint32_t npcRefId, const std::string& npcName)>;
  using IsPuppetRefFn = std::function<bool(uint32_t refId)>;
  using OnPuppetActivateFn = std::function<void(uint32_t refId)>;
  using IsSlotNearbyFn = std::function<bool(uint8_t slot)>;

  void install(SendTalkFn sendTalk, NameLookupFn nameOf, PuppetTalkFn onPuppetTalk, IsPuppetRefFn isPuppetRef,
               OnPuppetActivateFn onPuppetActivate = nullptr, IsSlotNearbyFn isSlotNearby = nullptr);
  void setActive(bool active);
  void frame();
  void onTalk(const fo3coop::Talk& t);
  void onPlayerLeft(uint8_t slot);
  void reset();

  Overlay::DialogueBanner overlayBanner() const;

private:
  struct RemoteConversation {
    uint8_t slot = fo3coop::kNoSlot;
    std::string playerName;
    std::string npcName;
    std::vector<Overlay::DialogueLine> lines;
  };

  // Callbacks used from the static hook thunks.
  bool isNpcBusy(uint32_t npcRefId, std::string& holderName, std::string& npcName) const;
  void onLocalOpen(uint32_t npcRefId, const std::string& npcName);
  void onLocalPlayerChoice(const std::string& text);
  void onLocalNpcLine(const std::string& text);

  bool active_ = false;
  uint32_t localNpcId_ = 0;
  std::string localNpcName_;
  std::string lastNpcLine_;
  std::map<uint32_t, RemoteConversation> remote_;
  uint32_t focusedRemoteNpc_ = 0;

  SendTalkFn sendTalk_;
  NameLookupFn nameOf_;
  PuppetTalkFn onPuppetTalk_;
  IsPuppetRefFn isPuppetRef_;
  OnPuppetActivateFn onPuppetActivate_;
  IsSlotNearbyFn isSlotNearby_;

  friend void* __cdecl onOpenDialogHook(void* speaker, void* a2, void* a3);
  friend void __fastcall onSelectTopicHook(void* dialog, void* edx, void* menuTopic);
  friend void __fastcall onSubtitleSetHook(void* tile, void* edx, uint32_t traitId, const char* text, uint32_t prop);
};
