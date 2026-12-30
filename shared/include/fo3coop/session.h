#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "fo3coop/net_client.h"
#include "fo3coop/protocol.h"

/*
 * The client side of a session, shared by the game plugin and the bots, so the bots test the
 * exact logic the game runs. It turns messages into callbacks and keeps the bookkeeping (slot,
 * players, phase, last applied event, snapshot upload/download). It never touches the game:
 * whoever implements SessionHooks does.
 *
 * Single-threaded: call everything from one thread (the game's main thread in the plugin).
 */

namespace fo3coop {

class ClientSession;

class SessionHooks {
public:
  virtual ~SessionHooks() = default;
  virtual void onWelcome(uint8_t /*slot*/, const std::vector<PlayerInfo>& /*players*/) {}
  virtual void onRejected(RejectReason /*reason*/, const std::string& /*detail*/) {}
  virtual void onPlayerJoined(const PlayerInfo&) {}
  virtual void onPlayerLeft(const PlayerInfo&) {}
  virtual void onPhase(Phase /*phase*/, const std::string& /*detail*/) {}
  virtual void onPlayerState(const PlayerState&) {}
  virtual void onPlayerLook(const PlayerLook&) {}
  virtual void onTalk(const Talk&) {}
  virtual void onNpcBatch(const NpcBatch&) {}
  virtual void onPropMotion(const PropMotion&) {}
  virtual void onWorldClock(const WorldClock&) {}
  virtual void onParty(const PartyMsg&) {}
  virtual void onInteract(const InteractMsg&) {}
  virtual void onCombat(const CombatMsg&) {}
  virtual void onEvent(const EventCommit&) {}
  virtual void onCellOwner(uint32_t /*cell*/, uint8_t /*owner*/) {}
  virtual void onContainerGrant(const ContainerGrant&) {}
  // Host: the server wants the world. Answer later with ClientSession::provideSnapshot() or
  // abortSnapshot() — saving takes the game a moment.
  virtual void onSnapshotRequested(uint32_t /*transferId*/) {}
  // Guest: the host's world arrived intact. Load it, then call ClientSession::snapshotLoaded().
  virtual void onSnapshotReady(std::vector<uint8_t> /*data*/, uint64_t /*seq*/) {}
};

class ClientSession {
public:
  ClientSession(ClientLink& link, SessionHooks& hooks) : link_(link), hooks_(hooks) {}

  // Feed network events in the order they arrived.
  void onConnected(const Hello& hello);
  void onMessage(const std::vector<uint8_t>& data);
  void onDisconnected();
  // Call every frame/tick: streams an upload without flooding the link.
  void update();

  // Host side.
  void setHostStatus(const HostStatus& status);
  void provideSnapshot(uint32_t transferId, std::vector<uint8_t> data, uint64_t seq);
  void abortSnapshot(uint32_t transferId, const std::string& reason);

  // Guest side.
  void snapshotLoaded();

  void sendPlayerState(const PlayerState& state);
  void sendPlayerLook(const PlayerLook& look);
  void sendTalk(const Talk& talk);
  void sendNpcBatch(const NpcBatch& batch);
  void sendPropMotion(const PropMotion& motion);
  void sendWorldClock(const WorldClock& clock);  // host only
  void sendParty(const PartyMsg& party);
  void sendInteract(const InteractMsg& msg);
  void sendCombat(const CombatMsg& msg);
  void proposeEvent(EventKind kind, std::vector<uint8_t> payload);
  void openContainer(uint32_t ref);
  void closeContainer(uint32_t ref);
  void setCellPresence(bool paused, std::vector<uint32_t> cells);
  void sendCharacterRecord(std::vector<uint8_t> blob);

  bool connected() const { return connected_; }
  bool rejected() const { return rejected_; }
  uint8_t slot() const { return slot_; }
  bool isHost() const { return role_ == Role::Host; }
  Phase phase() const { return phase_; }
  uint64_t appliedSeq() const { return applied_; }
  uint32_t malformed() const { return malformed_; }
  uint32_t gaps() const { return gaps_; }
  const std::map<uint8_t, PlayerInfo>& players() const { return players_; }

private:
  template <class M>
  void send(const M& m) {
    link_.send(channelOf(M::kType), encode(m));
  }

  ClientLink& link_;
  SessionHooks& hooks_;

  bool connected_ = false;
  bool rejected_ = false;
  bool welcomed_ = false;
  Role role_ = Role::Guest;
  uint8_t slot_ = kNoSlot;
  Phase phase_ = Phase::Handshake;
  uint64_t applied_ = 0;
  uint32_t malformed_ = 0;
  uint32_t gaps_ = 0;
  std::map<uint8_t, PlayerInfo> players_;

  HostStatus status_{};
  bool statusDirty_ = false;

  struct Upload {
    bool active = false;
    uint32_t transferId = 0;
    std::vector<uint8_t> data;
    uint32_t offset = 0;
  } upload_;

  struct Download {
    bool active = false;
    uint32_t transferId = 0;
    uint64_t seq = 0;
    uint32_t size = 0;
    uint32_t crc = 0;
    std::vector<uint8_t> data;
  } download_;
  bool loadPending_ = false;
  uint64_t loadSeq_ = 0;
};

}  // namespace fo3coop
