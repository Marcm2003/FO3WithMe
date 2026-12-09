#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "fo3coop/protocol.h"

// In-world player-to-player interaction & official Fallout 3 BarterMenu trading.
//
// Pressing E / A on a remote player's puppet opens a native Fallout 3 MessageMenu with:
//   - Request / Accept Trade (opens Fallout 3's official BarterMenu vendor screen, followed by
//     an explicit confirmation popup on the partner's side so items/caps swap atomically)
//   - Heal with Stimpak (consumes 1 Stimpak to restore teammate health)
//   - Context-sensitive Party action (Accept Invite / Invite to Party / Kick from Party)
//   - Wave emote
//
// All modal popups and trade transitions are guarded against cutscenes (DisablePlayerControls)
// and other open menus so DLC/intro scripted sequences (Metro ride, VR pod, Zeta, etc.) never stall.
class Interact {
public:
  struct Callbacks {
    std::function<void(const fo3coop::InteractMsg&)> sendInteract;
    std::function<void(const fo3coop::PartyMsg&)> sendParty;
    std::function<std::string(uint8_t slot)> nameOf;
    std::function<uint32_t(uint8_t slot)> puppetRefOf;
    std::function<void(uint8_t slot)> onRemoteEmote;
    std::function<uint8_t()> mySlot;
    std::function<uint8_t(uint8_t slot)> partyOf;
    std::function<uint8_t()> pendingPartyInviteFrom;
    std::function<void()> clearPendingPartyInvite;
    // A teammate used a Stimpak on us (InteractOp::Revive): true when it got us up (we were down).
    std::function<bool(uint8_t slot)> onRevived;
  };

  void init(Callbacks cb);

  // Called when the local player activates (E / A) a remote player's puppet in the world.
  void onActivatePlayer(uint8_t targetSlot, uint64_t nowMs);
  // Called when the local player activates the puppet of a teammate who is down: a Stimpak gets
  // them up.
  void onRevivePlayer(uint8_t targetSlot, uint64_t nowMs);

  // Called when an InteractMsg arrives over the network.
  void onMessage(const fo3coop::InteractMsg& msg, uint64_t nowMs);

  // Called every main-thread frame between engine ticks.
  void frame(bool active, bool inCutscene, uint64_t nowMs);

  void onPlayerLeft(uint8_t slot);
  void reset();

private:
  enum class ModalKind {
    None,
    PlayerActions,    // Walk-up E/A menu on targetSlot
    IncomingRequest,  // Target received TradeRequest
    ConfirmOffer,     // Partner received TradeOffer from BarterMenu
  };

  struct ActionBinding {
    enum class Kind { TradeRequest, TradeAccept, HealStimpak, PartyInvite, PartyAccept, PartyKick, Wave, Cancel };
    Kind kind = Kind::Cancel;
    const char* label = "";
  };

  void handleModalResult(int8_t btn, uint64_t nowMs);
  void openPlayerActionMenu(uint8_t targetSlot);
  void openIncomingRequestModal(uint8_t fromSlot, uint32_t tradeId);
  void openConfirmOfferModal(const fo3coop::InteractMsg& offer);
  void beginBarterSession(uint8_t partnerSlot, uint32_t tradeId, int32_t partnerCaps,
                          const std::vector<fo3coop::TradeItem>& partnerItems);
  void finishBarterSession();
  void cleanupBarterPuppet();

  Callbacks cb_;

  // Active native MessageMenu state (callback stores button index; processed next frame).
  ModalKind modalKind_ = ModalKind::None;
  uint8_t modalSlot_ = fo3coop::kNoSlot;
  uint32_t modalTradeId_ = 0;
  std::vector<ActionBinding> modalActions_;
  fo3coop::InteractMsg modalOffer_;
  uint64_t lastActivateAt_ = 0;
  uint64_t lastReviveAt_ = 0;

  // Pending incoming trade request (remembered briefly so player can also press E on requester).
  uint8_t incomingReqSlot_ = fo3coop::kNoSlot;
  uint32_t incomingReqTradeId_ = 0;
  uint64_t incomingReqAt_ = 0;

  // Outgoing request / offer tracking.
  uint32_t nextTradeId_ = 1;
  uint8_t awaitingAcceptSlot_ = fo3coop::kNoSlot;
  uint32_t awaitingAcceptTradeId_ = 0;

  // Active local BarterMenu session (initiator A browsing partner B's inventory).
  bool barterActive_ = false;
  bool barterSeenOpen_ = false;
  uint8_t barterPartnerSlot_ = fo3coop::kNoSlot;
  uint32_t barterTradeId_ = 0;
  uint32_t barterPuppetRefId_ = 0;
  std::map<uint32_t, uint32_t> preBarterInv_;
  int32_t preBarterCaps_ = 0;

  // Pending offer sent by initiator A awaiting B's TradeConfirm.
  bool awaitingConfirm_ = false;
  fo3coop::InteractMsg sentOffer_;
};
