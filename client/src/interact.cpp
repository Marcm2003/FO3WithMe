#include "interact.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <sstream>

#include "fo3coop/log.h"
#include "game.h"

using namespace fo3coop;

namespace {

constexpr uint32_t kCapsFormId = 0x0000000F;
constexpr uint32_t kStimpakFormId = 0x00015169;
constexpr float kStimpakHealAmount = 45.0f;
constexpr uint64_t kActivateCooldownMs = 800;
constexpr uint64_t kRequestTtlMs = 20000;

std::atomic<int8_t> gPendingMsgButton{-1};

void __cdecl onInteractMsgBoxCallback() { gPendingMsgButton.store(game::getMessageBoxResult()); }

std::map<uint32_t, uint32_t> toCountMap(const std::vector<TradeItem>& items) {
  std::map<uint32_t, uint32_t> m;
  for (const auto& it : items) {
    if (it.formId && it.count > 0) m[it.formId] += it.count;
  }
  return m;
}

std::string summarizeSide(const std::vector<TradeItem>& items, int32_t capsPositive) {
  std::ostringstream os;
  size_t shown = 0;
  for (const auto& it : items) {
    if (shown > 0) os << ", ";
    if (shown >= 4) {
      os << "+" << (items.size() - shown) << " more";
      break;
    }
    std::string nm = game::formName(it.formId);
    if (nm.empty()) {
      char buf[16];
      std::snprintf(buf, sizeof buf, "Item %08X", it.formId);
      nm = buf;
    }
    os << it.count << "x " << nm;
    ++shown;
  }
  if (capsPositive > 0) {
    if (shown > 0) os << ", ";
    os << capsPositive << " Caps";
    ++shown;
  }
  return shown == 0 ? "Nothing" : os.str();
}

bool playerHasItems(const std::vector<TradeItem>& items, int32_t requiredCaps) {
  if (requiredCaps > 0 && static_cast<int64_t>(game::getPlayerItemCount(kCapsFormId)) < requiredCaps) return false;
  for (const auto& it : items) {
    if (game::getPlayerItemCount(it.formId) < it.count) return false;
  }
  return true;
}

void applyAtomicSwap(const std::vector<TradeItem>& toRemove, const std::vector<TradeItem>& toAdd, int32_t capsDeltaAdd) {
  for (const auto& it : toRemove) game::removePlayerItem(it.formId, it.count);
  for (const auto& it : toAdd) game::addPlayerItem(it.formId, it.count);
  if (capsDeltaAdd > 0)
    game::addPlayerItem(kCapsFormId, static_cast<uint32_t>(capsDeltaAdd));
  else if (capsDeltaAdd < 0)
    game::removePlayerItem(kCapsFormId, static_cast<uint32_t>(-capsDeltaAdd));
}

}  // namespace

void Interact::init(Callbacks cb) { cb_ = std::move(cb); }

void Interact::reset() {
  cleanupBarterPuppet();
  gPendingMsgButton.store(-1);
  modalKind_ = ModalKind::None;
  modalSlot_ = kNoSlot;
  modalTradeId_ = 0;
  modalActions_.clear();
  modalOffer_ = {};
  incomingReqSlot_ = kNoSlot;
  incomingReqTradeId_ = 0;
  incomingReqAt_ = 0;
  awaitingAcceptSlot_ = kNoSlot;
  awaitingAcceptTradeId_ = 0;
  barterActive_ = false;
  barterSeenOpen_ = false;
  barterPartnerSlot_ = kNoSlot;
  barterTradeId_ = 0;
  barterPuppetRefId_ = 0;
  preBarterInv_.clear();
  preBarterCaps_ = 0;
  awaitingConfirm_ = false;
  sentOffer_ = {};
}

void Interact::onPlayerLeft(uint8_t slot) {
  if (incomingReqSlot_ == slot) {
    incomingReqSlot_ = kNoSlot;
    incomingReqTradeId_ = 0;
  }
  if (awaitingAcceptSlot_ == slot) {
    awaitingAcceptSlot_ = kNoSlot;
    awaitingAcceptTradeId_ = 0;
  }
  if (barterActive_ && barterPartnerSlot_ == slot) {
    cleanupBarterPuppet();
    barterActive_ = false;
    barterSeenOpen_ = false;
  }
  if (awaitingConfirm_ && sentOffer_.targetSlot == slot) {
    awaitingConfirm_ = false;
    sentOffer_ = {};
    game::notify("Trade cancelled: player disconnected.");
  }
}

void Interact::onActivatePlayer(uint8_t targetSlot, uint64_t nowMs) {
  if (targetSlot == kNoSlot || modalKind_ != ModalKind::None || barterActive_) return;
  if (nowMs - lastActivateAt_ < kActivateCooldownMs) return;
  if (game::isInCutscene() || game::isAnyMenuOpen()) return;
  lastActivateAt_ = nowMs;
  openPlayerActionMenu(targetSlot);
}

void Interact::onRevivePlayer(uint8_t targetSlot, uint64_t nowMs) {
  if (targetSlot == kNoSlot || nowMs - lastReviveAt_ < kActivateCooldownMs) return;
  lastReviveAt_ = nowMs;
  const std::string name = cb_.nameOf ? cb_.nameOf(targetSlot) : ("Player " + std::to_string(targetSlot));
  if (game::getPlayerItemCount(kStimpakFormId) == 0) {
    const std::string tip = "You need a Stimpak to revive " + name + ". Crouching next to them for 2 seconds helps them up too.";
    game::notify(tip.c_str(), 5.0f);
    return;
  }
  game::removePlayerItem(kStimpakFormId, 1);
  if (cb_.sendInteract) {
    InteractMsg revive;
    revive.op = InteractOp::Revive;
    revive.targetSlot = targetSlot;
    cb_.sendInteract(revive);
  }
  const std::string tip = "You used a Stimpak to revive " + name + ".";
  game::notify(tip.c_str());
  LOG_INFO("interact: used a Stimpak to revive slot %u (%s)", targetSlot, name.c_str());
}

void Interact::openPlayerActionMenu(uint8_t targetSlot) {
  modalActions_.clear();
  const std::string name = cb_.nameOf ? cb_.nameOf(targetSlot) : ("Player " + std::to_string(targetSlot));

  const bool hasPendingTradeFromThem = (incomingReqSlot_ == targetSlot && incomingReqTradeId_ != 0);
  if (hasPendingTradeFromThem) {
    modalActions_.push_back({ActionBinding::Kind::TradeAccept, "Accept Trade"});
  } else {
    modalActions_.push_back({ActionBinding::Kind::TradeRequest, "Request Trade"});
  }

  modalActions_.push_back({ActionBinding::Kind::HealStimpak, "Heal with Stimpak"});

  const uint8_t mySlot = cb_.mySlot ? cb_.mySlot() : kNoSlot;
  const uint8_t myParty = cb_.partyOf ? cb_.partyOf(mySlot) : 0;
  const uint8_t theirParty = cb_.partyOf ? cb_.partyOf(targetSlot) : 0;
  const uint8_t pendingPartyFrom = cb_.pendingPartyInviteFrom ? cb_.pendingPartyInviteFrom() : kNoSlot;
  if (pendingPartyFrom == targetSlot) {
    modalActions_.push_back({ActionBinding::Kind::PartyAccept, "Accept Party Invite"});
  } else if (myParty != 0 && myParty == mySlot && theirParty == myParty) {
    modalActions_.push_back({ActionBinding::Kind::PartyKick, "Kick from Party"});
  } else if (myParty == 0 || (myParty == mySlot && theirParty != myParty)) {
    modalActions_.push_back({ActionBinding::Kind::PartyInvite, "Invite to Party"});
  }

  modalActions_.push_back({ActionBinding::Kind::Wave, "Wave"});
  modalActions_.push_back({ActionBinding::Kind::Cancel, "Cancel"});

  const std::string body =
      hasPendingTradeFromThem ? (name + " wants to trade with you.\nChoose an action:") : (name + "\nChoose an action:");
  gPendingMsgButton.store(-1);
  const char* b0 = modalActions_.size() > 0 ? modalActions_[0].label : nullptr;
  const char* b1 = modalActions_.size() > 1 ? modalActions_[1].label : nullptr;
  const char* b2 = modalActions_.size() > 2 ? modalActions_[2].label : nullptr;
  const char* b3 = modalActions_.size() > 3 ? modalActions_[3].label : nullptr;
  const char* b4 = modalActions_.size() > 4 ? modalActions_[4].label : nullptr;

  if (game::showMessageBox(body.c_str(), "", &onInteractMsgBoxCallback, b0, b1, b2, b3, b4)) {
    modalKind_ = ModalKind::PlayerActions;
    modalSlot_ = targetSlot;
    modalTradeId_ = hasPendingTradeFromThem ? incomingReqTradeId_ : 0;
  } else {
    modalActions_.clear();
  }
}

void Interact::openIncomingRequestModal(uint8_t fromSlot, uint32_t tradeId) {
  const std::string name = cb_.nameOf ? cb_.nameOf(fromSlot) : ("Player " + std::to_string(fromSlot));
  const std::string body = name + " wants to trade with you.\nAllow them to browse your non-equipped items?";
  gPendingMsgButton.store(-1);
  if (game::showMessageBox(body.c_str(), "", &onInteractMsgBoxCallback, "Accept Trade", "Decline")) {
    modalKind_ = ModalKind::IncomingRequest;
    modalSlot_ = fromSlot;
    modalTradeId_ = tradeId;
  }
}

void Interact::openConfirmOfferModal(const InteractMsg& offer) {
  const std::string name = cb_.nameOf ? cb_.nameOf(offer.fromSlot) : ("Player " + std::to_string(offer.fromSlot));
  const std::string youGet = summarizeSide(offer.giveItems, offer.caps > 0 ? offer.caps : 0);
  const std::string youGive = summarizeSide(offer.takeItems, offer.caps < 0 ? -offer.caps : 0);
  const std::string body = "Trade offer from " + name + ":\n\nYou receive: " + youGet + "\nYou give: " + youGive;
  gPendingMsgButton.store(-1);
  if (game::showMessageBox(body.c_str(), "", &onInteractMsgBoxCallback, "Confirm Trade", "Decline")) {
    modalKind_ = ModalKind::ConfirmOffer;
    modalSlot_ = offer.fromSlot;
    modalTradeId_ = offer.tradeId;
    modalOffer_ = offer;
  }
}

void Interact::onMessage(const InteractMsg& msg, uint64_t nowMs) {
  const std::string senderName = cb_.nameOf ? cb_.nameOf(msg.fromSlot) : ("Player " + std::to_string(msg.fromSlot));
  switch (msg.op) {
    case InteractOp::TradeRequest: {
      if (game::isInCutscene() || barterActive_ || modalKind_ != ModalKind::None) {
        if (cb_.sendInteract) {
          InteractMsg busy;
          busy.op = InteractOp::TradeBusy;
          busy.targetSlot = msg.fromSlot;
          busy.tradeId = msg.tradeId;
          cb_.sendInteract(busy);
        }
        return;
      }
      incomingReqSlot_ = msg.fromSlot;
      incomingReqTradeId_ = msg.tradeId;
      incomingReqAt_ = nowMs;
      if (!game::isAnyMenuOpen()) {
        openIncomingRequestModal(msg.fromSlot, msg.tradeId);
      } else {
        const std::string tip = senderName + " wants to trade! Close menus and press E on them to accept.";
        game::notify(tip.c_str(), 6.0f);
      }
      break;
    }

    case InteractOp::TradeAccept: {
      if (msg.fromSlot != awaitingAcceptSlot_ || msg.tradeId != awaitingAcceptTradeId_) return;
      awaitingAcceptSlot_ = kNoSlot;
      awaitingAcceptTradeId_ = 0;
      if (game::isInCutscene() || game::isAnyMenuOpen()) {
        if (cb_.sendInteract) {
          InteractMsg cancel;
          cancel.op = InteractOp::TradeDecline;
          cancel.targetSlot = msg.fromSlot;
          cancel.tradeId = msg.tradeId;
          cb_.sendInteract(cancel);
        }
        return;
      }
      beginBarterSession(msg.fromSlot, msg.tradeId, msg.caps, msg.giveItems);
      break;
    }

    case InteractOp::TradeDecline: {
      if (awaitingAcceptSlot_ == msg.fromSlot && awaitingAcceptTradeId_ == msg.tradeId) {
        awaitingAcceptSlot_ = kNoSlot;
        awaitingAcceptTradeId_ = 0;
        const std::string tip = senderName + " declined the trade.";
        game::notify(tip.c_str());
      } else if (awaitingConfirm_ && sentOffer_.targetSlot == msg.fromSlot && sentOffer_.tradeId == msg.tradeId) {
        awaitingConfirm_ = false;
        sentOffer_ = {};
        const std::string tip = senderName + " declined your trade offer.";
        game::notify(tip.c_str());
      } else if (incomingReqSlot_ == msg.fromSlot && incomingReqTradeId_ == msg.tradeId) {
        incomingReqSlot_ = kNoSlot;
        incomingReqTradeId_ = 0;
      }
      break;
    }

    case InteractOp::TradeBusy: {
      if (awaitingAcceptSlot_ == msg.fromSlot && awaitingAcceptTradeId_ == msg.tradeId) {
        awaitingAcceptSlot_ = kNoSlot;
        awaitingAcceptTradeId_ = 0;
        const std::string tip = senderName + " is busy in a cutscene or menu.";
        game::notify(tip.c_str());
      }
      break;
    }

    case InteractOp::TradeOffer: {
      if (game::isInCutscene() || game::isAnyMenuOpen() || modalKind_ != ModalKind::None) {
        if (cb_.sendInteract) {
          InteractMsg decline;
          decline.op = InteractOp::TradeDecline;
          decline.targetSlot = msg.fromSlot;
          decline.tradeId = msg.tradeId;
          cb_.sendInteract(decline);
        }
        return;
      }
      openConfirmOfferModal(msg);
      break;
    }

    case InteractOp::TradeConfirm: {
      if (!awaitingConfirm_ || sentOffer_.targetSlot != msg.fromSlot || sentOffer_.tradeId != msg.tradeId) return;
      const InteractMsg offer = sentOffer_;
      awaitingConfirm_ = false;
      sentOffer_ = {};
      const int32_t reqCaps = offer.caps > 0 ? offer.caps : 0;
      if (!playerHasItems(offer.giveItems, reqCaps)) {
        game::notify("Trade failed: your inventory changed before confirmation.");
        return;
      }
      applyAtomicSwap(offer.giveItems, offer.takeItems, -offer.caps);
      const std::string tip = "Trade completed with " + senderName + "!";
      game::notify(tip.c_str(), 5.0f);
      LOG_INFO("trade #%u completed with slot %u (%zu given, %zu taken, caps=%d)", offer.tradeId, msg.fromSlot, offer.giveItems.size(),
               offer.takeItems.size(), offer.caps);
      break;
    }

    case InteractOp::HealStimpak: {
      const float amount = msg.caps > 0 ? static_cast<float>(msg.caps) : kStimpakHealAmount;
      game::restorePlayerHealth(amount);
      const std::string tip = senderName + " healed you with a Stimpak!";
      game::notify(tip.c_str(), 4.5f);
      LOG_INFO("interact: healed +%.0f HP by slot %u (%s)", amount, msg.fromSlot, senderName.c_str());
      break;
    }

    case InteractOp::Revive: {
      // Up already (the timer, a crouching teammate): the Stimpak still heals.
      if (cb_.onRevived && cb_.onRevived(msg.fromSlot)) break;
      game::restorePlayerHealth(kStimpakHealAmount);
      const std::string tip = senderName + " healed you with a Stimpak!";
      game::notify(tip.c_str(), 4.5f);
      LOG_INFO("interact: a Stimpak to revive from slot %u (%s) found us up: healed +%.0f HP", msg.fromSlot, senderName.c_str(),
               kStimpakHealAmount);
      break;
    }

    case InteractOp::Emote: {
      if (cb_.onRemoteEmote) cb_.onRemoteEmote(msg.fromSlot);
      const std::string tip = senderName + " waves at you.";
      game::notify(tip.c_str(), 3.0f);
      break;
    }
  }
}

void Interact::beginBarterSession(uint8_t partnerSlot, uint32_t tradeId, int32_t partnerCaps,
                                  const std::vector<TradeItem>& partnerItems) {
  const uint32_t puppetRefId = cb_.puppetRefOf ? cb_.puppetRefOf(partnerSlot) : 0;
  void* puppetRef = puppetRefId ? game::findRef(puppetRefId) : nullptr;
  if (!puppetRef) {
    game::notify("Cannot open trade: move closer to the other player.");
    return;
  }

  std::vector<TradeItem> myInv;
  int32_t myCaps = 0;
  if (!game::readPlayerInventory(myInv, myCaps, true)) {
    game::notify("Cannot read inventory for trade.");
    return;
  }

  // Populate the teammate's puppet with their tradable items & caps so Fallout 3's official
  // BarterMenu displays their exact offerings and Caps balance.
  game::clearNonEquippedItems(puppetRef);
  if (partnerCaps > 0) game::addActorItem(puppetRef, kCapsFormId, static_cast<uint32_t>(partnerCaps));
  for (const auto& it : partnerItems) {
    if (it.formId && it.count > 0) game::addActorItem(puppetRef, it.formId, it.count);
  }

  if (!game::openBarterMenu(puppetRef)) {
    game::clearNonEquippedItems(puppetRef);
    game::notify("Could not open Barter menu.");
    return;
  }

  barterActive_ = true;
  barterSeenOpen_ = game::isBarterMenuOpen();
  barterPartnerSlot_ = partnerSlot;
  barterTradeId_ = tradeId;
  barterPuppetRefId_ = puppetRefId;
  preBarterInv_ = toCountMap(myInv);
  preBarterCaps_ = myCaps;
  LOG_INFO("trade #%u: opened official BarterMenu with slot %u (%zu partner items, %d caps)", tradeId, partnerSlot,
           partnerItems.size(), partnerCaps);
}

void Interact::cleanupBarterPuppet() {
  if (barterPuppetRefId_) {
    if (void* puppetRef = game::findRef(barterPuppetRefId_)) {
      game::clearNonEquippedItems(puppetRef);
    }
    barterPuppetRefId_ = 0;
  }
}

void Interact::finishBarterSession() {
  const uint8_t partnerSlot = barterPartnerSlot_;
  const uint32_t tradeId = barterTradeId_;
  const auto beforeInv = preBarterInv_;
  const int32_t beforeCaps = preBarterCaps_;

  cleanupBarterPuppet();
  barterActive_ = false;
  barterSeenOpen_ = false;
  barterPartnerSlot_ = kNoSlot;
  barterTradeId_ = 0;
  preBarterInv_.clear();
  preBarterCaps_ = 0;

  std::vector<TradeItem> afterVec;
  int32_t afterCaps = 0;
  if (!game::readPlayerInventory(afterVec, afterCaps, true)) return;
  const auto afterInv = toCountMap(afterVec);

  std::vector<TradeItem> giveItems;  // items A gave to puppet (count decreased on A)
  std::vector<TradeItem> takeItems;  // items A took from puppet (count increased on A)
  for (const auto& [fid, bCnt] : beforeInv) {
    const auto it = afterInv.find(fid);
    const uint32_t aCnt = it == afterInv.end() ? 0u : it->second;
    if (aCnt < bCnt) giveItems.push_back({fid, bCnt - aCnt});
  }
  for (const auto& [fid, aCnt] : afterInv) {
    const auto it = beforeInv.find(fid);
    const uint32_t bCnt = it == beforeInv.end() ? 0u : it->second;
    if (aCnt > bCnt) takeItems.push_back({fid, aCnt - bCnt});
  }

  // Positive capsDelta means A paid caps to B; negative means B paid caps to A.
  const int32_t capsDelta = beforeCaps - afterCaps;

  if (giveItems.empty() && takeItems.empty() && capsDelta == 0) {
    if (cb_.sendInteract) {
      InteractMsg cancel;
      cancel.op = InteractOp::TradeDecline;
      cancel.targetSlot = partnerSlot;
      cancel.tradeId = tradeId;
      cb_.sendInteract(cancel);
    }
    game::notify("Trade cancelled.");
    return;
  }

  // Revert the local BarterMenu mutation until the partner explicitly confirms the deal!
  applyAtomicSwap(takeItems, giveItems, capsDelta);

  InteractMsg offer;
  offer.op = InteractOp::TradeOffer;
  offer.targetSlot = partnerSlot;
  offer.tradeId = tradeId;
  offer.caps = capsDelta;
  offer.giveItems = std::move(giveItems);
  offer.takeItems = std::move(takeItems);

  awaitingConfirm_ = true;
  sentOffer_ = offer;
  if (cb_.sendInteract) cb_.sendInteract(offer);

  const std::string name = cb_.nameOf ? cb_.nameOf(partnerSlot) : ("Player " + std::to_string(partnerSlot));
  const std::string tip = "Trade offer sent to " + name + " — waiting for confirmation...";
  game::notify(tip.c_str(), 5.0f);
  LOG_INFO("trade #%u: sent offer to slot %u (%zu give, %zu take, caps=%d)", tradeId, partnerSlot, sentOffer_.giveItems.size(),
           sentOffer_.takeItems.size(), sentOffer_.caps);
}

void Interact::handleModalResult(int8_t btn, uint64_t nowMs) {
  const ModalKind kind = modalKind_;
  const uint8_t slot = modalSlot_;
  const uint32_t tradeId = modalTradeId_;
  const auto actions = modalActions_;
  const InteractMsg offer = modalOffer_;

  modalKind_ = ModalKind::None;
  modalSlot_ = kNoSlot;
  modalTradeId_ = 0;
  modalActions_.clear();
  modalOffer_ = {};

  if (btn < 0) return;

  if (kind == ModalKind::PlayerActions) {
    const auto idx = static_cast<size_t>(btn);
    if (idx >= actions.size()) return;
    const std::string name = cb_.nameOf ? cb_.nameOf(slot) : ("Player " + std::to_string(slot));
    switch (actions[idx].kind) {
      case ActionBinding::Kind::TradeRequest: {
        const uint32_t id = nextTradeId_++;
        awaitingAcceptSlot_ = slot;
        awaitingAcceptTradeId_ = id;
        if (cb_.sendInteract) {
          InteractMsg req;
          req.op = InteractOp::TradeRequest;
          req.targetSlot = slot;
          req.tradeId = id;
          cb_.sendInteract(req);
        }
        const std::string tip = "Trade request sent to " + name + "...";
        game::notify(tip.c_str());
        break;
      }
      case ActionBinding::Kind::TradeAccept: {
        incomingReqSlot_ = kNoSlot;
        incomingReqTradeId_ = 0;
        std::vector<TradeItem> inv;
        int32_t caps = 0;
        game::readPlayerInventory(inv, caps, false);
        if (inv.size() > kMaxTradeItems) inv.resize(kMaxTradeItems);
        if (cb_.sendInteract) {
          InteractMsg acc;
          acc.op = InteractOp::TradeAccept;
          acc.targetSlot = slot;
          acc.tradeId = tradeId;
          acc.caps = caps;
          acc.giveItems = std::move(inv);
          cb_.sendInteract(acc);
        }
        const std::string tip = "Trade accepted — " + name + " is browsing your items.";
        game::notify(tip.c_str());
        break;
      }
      case ActionBinding::Kind::HealStimpak: {
        if (game::getPlayerItemCount(kStimpakFormId) == 0) {
          game::notify("You have no Stimpaks to give.");
          break;
        }
        game::removePlayerItem(kStimpakFormId, 1);
        if (cb_.sendInteract) {
          InteractMsg heal;
          heal.op = InteractOp::HealStimpak;
          heal.targetSlot = slot;
          heal.caps = static_cast<int32_t>(kStimpakHealAmount);
          cb_.sendInteract(heal);
        }
        const std::string tip = "Used 1 Stimpak to heal " + name + "!";
        game::notify(tip.c_str());
        break;
      }
      case ActionBinding::Kind::PartyInvite: {
        if (cb_.sendParty) {
          const uint8_t mySlot = cb_.mySlot ? cb_.mySlot() : kNoSlot;
          if (cb_.partyOf && cb_.partyOf(mySlot) == 0) cb_.sendParty(PartyMsg{PartyOp::Create, 0, 0, {}});
          cb_.sendParty(PartyMsg{PartyOp::Invite, 0, slot, {}});
        }
        const std::string tip = "Invited " + name + " to your party.";
        game::notify(tip.c_str());
        break;
      }
      case ActionBinding::Kind::PartyAccept: {
        if (cb_.clearPendingPartyInvite) cb_.clearPendingPartyInvite();
        if (cb_.sendParty) cb_.sendParty(PartyMsg{PartyOp::Accept, 0, slot, {}});
        break;
      }
      case ActionBinding::Kind::PartyKick: {
        if (cb_.sendParty) cb_.sendParty(PartyMsg{PartyOp::Kick, 0, slot, {}});
        break;
      }
      case ActionBinding::Kind::Wave: {
        if (cb_.sendInteract) {
          InteractMsg emote;
          emote.op = InteractOp::Emote;
          emote.targetSlot = slot;
          cb_.sendInteract(emote);
        }
        const std::string tip = "You waved at " + name + ".";
        game::notify(tip.c_str(), 2.5f);
        break;
      }
      case ActionBinding::Kind::Cancel:
        break;
    }
    return;
  }

  if (kind == ModalKind::IncomingRequest) {
    incomingReqSlot_ = kNoSlot;
    incomingReqTradeId_ = 0;
    const std::string name = cb_.nameOf ? cb_.nameOf(slot) : ("Player " + std::to_string(slot));
    if (btn == 0) {
      std::vector<TradeItem> inv;
      int32_t caps = 0;
      game::readPlayerInventory(inv, caps, false);
      if (inv.size() > kMaxTradeItems) inv.resize(kMaxTradeItems);
      if (cb_.sendInteract) {
        InteractMsg acc;
        acc.op = InteractOp::TradeAccept;
        acc.targetSlot = slot;
        acc.tradeId = tradeId;
        acc.caps = caps;
        acc.giveItems = std::move(inv);
        cb_.sendInteract(acc);
      }
      const std::string tip = "Trade accepted — " + name + " is browsing your items.";
      game::notify(tip.c_str());
    } else if (cb_.sendInteract) {
      InteractMsg dec;
      dec.op = InteractOp::TradeDecline;
      dec.targetSlot = slot;
      dec.tradeId = tradeId;
      cb_.sendInteract(dec);
    }
    return;
  }

  if (kind == ModalKind::ConfirmOffer) {
    const std::string name = cb_.nameOf ? cb_.nameOf(slot) : ("Player " + std::to_string(slot));
    if (btn == 0) {
      const int32_t reqCaps = offer.caps < 0 ? -offer.caps : 0;
      if (!playerHasItems(offer.takeItems, reqCaps)) {
        game::notify("Trade failed: you no longer have all requested items/caps.");
        if (cb_.sendInteract) {
          InteractMsg dec;
          dec.op = InteractOp::TradeDecline;
          dec.targetSlot = slot;
          dec.tradeId = tradeId;
          cb_.sendInteract(dec);
        }
        return;
      }
      applyAtomicSwap(offer.takeItems, offer.giveItems, offer.caps);
      if (cb_.sendInteract) {
        InteractMsg conf;
        conf.op = InteractOp::TradeConfirm;
        conf.targetSlot = slot;
        conf.tradeId = tradeId;
        cb_.sendInteract(conf);
      }
      const std::string tip = "Trade completed with " + name + "!";
      game::notify(tip.c_str(), 5.0f);
    } else {
      if (cb_.sendInteract) {
        InteractMsg dec;
        dec.op = InteractOp::TradeDecline;
        dec.targetSlot = slot;
        dec.tradeId = tradeId;
        cb_.sendInteract(dec);
      }
      const std::string tip = "Declined trade offer from " + name + ".";
      game::notify(tip.c_str());
    }
    (void)nowMs;
  }
}

void Interact::frame(bool active, bool inCutscene, uint64_t nowMs) {
  if (!active) {
    if (barterActive_ || modalKind_ != ModalKind::None) reset();
    return;
  }

  if (incomingReqSlot_ != kNoSlot && nowMs - incomingReqAt_ > kRequestTtlMs) {
    incomingReqSlot_ = kNoSlot;
    incomingReqTradeId_ = 0;
  }

  const int8_t clicked = gPendingMsgButton.exchange(-1);
  if (clicked >= 0 && modalKind_ != ModalKind::None) {
    handleModalResult(clicked, nowMs);
  }

  if (barterActive_) {
    const bool open = game::isBarterMenuOpen();
    if (open) {
      barterSeenOpen_ = true;
    } else if (barterSeenOpen_ || inCutscene) {
      finishBarterSession();
    }
  }
}
