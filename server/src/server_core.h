#pragma once
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "event_log.h"
#include "fo3coop/protocol.h"
#include "ownership.h"
#include "player_store.h"

/*
 * The session's authority (ARCHITECTURE §3–§5). Transport-agnostic and single-threaded: the ENet
 * loop feeds it in production, a fake transport with a fake clock feeds it in tests.
 */

namespace fo3coop::server {

using PeerId = uint32_t;

class Transport {
public:
  virtual ~Transport() = default;
  virtual void send(PeerId peer, Channel ch, std::vector<uint8_t> bytes) = 0;
  // Disconnect after what was already sent to it has gone out.
  virtual void disconnect(PeerId peer) = 0;
  virtual uint32_t queuedBytes(PeerId peer) const = 0;
};

struct ServerConfig {
  std::string hostToken;
  std::filesystem::path dataDir;
  uint8_t maxPlayers = kMaxPlayers;
  size_t maxLogBytes = 32u << 20;
};

struct ServerStats {
  uint32_t malformed = 0;
  uint32_t snapshotsRequested = 0;
  uint32_t snapshotsReceived = 0;
  uint32_t snapshotsServed = 0;
  uint64_t eventsCommitted = 0;
};

class ServerCore {
public:
  ServerCore(ServerConfig config, Transport& transport);

  void onConnect(PeerId peer);
  void onReceive(PeerId peer, Channel ch, const std::vector<uint8_t>& data);
  void onDisconnect(PeerId peer);
  void tick(uint64_t nowMs);

  size_t playerCount() const;
  std::optional<Phase> phaseOf(PeerId peer) const;
  uint8_t slotOf(PeerId peer) const;
  const EventLog& events() const { return log_; }
  const CellAuthority& cells() const { return cells_; }
  uint8_t containerHolder(uint32_t ref) const;
  uint8_t talkHolder(uint32_t npc) const;
  const ServerStats& stats() const { return stats_; }

private:
  struct Client {
    PeerId peer = 0;
    bool hello = false;
    bool closing = false;  // rejected; waiting for the transport to drop it
    bool isHost = false;
    uint8_t slot = kNoSlot;
    uint32_t joinOrder = 0;
    std::string playerId;
    std::string name;
    CompatProfile compat;
    Phase phase = Phase::Handshake;
    // Snapshot streaming to this guest. The bytes are shared and immutable, so a newer snapshot
    // arriving meanwhile never pulls the rug from under a stream in progress.
    bool streaming = false;
    std::shared_ptr<const std::vector<uint8_t>> stream;
    uint32_t streamTransfer = 0;
    uint32_t streamOffset = 0;
    uint64_t snapshotSeq = 0;
  };

  template <class M>
  void sendTo(const Client& c, const M& m) {
    transport_.send(c.peer, channelOf(M::kType), encode(m));
  }
  template <class M, class Pred>
  void broadcast(const M& m, Pred include) {
    const auto bytes = encode(m);
    for (auto& [peer, c] : clients_)
      if (c.hello && !c.closing && include(c)) transport_.send(peer, channelOf(M::kType), bytes);
  }

  void handleHello(Client& c, const std::vector<uint8_t>& data);
  void handleHostStatus(Client& c, const HostStatus& s);
  void reject(Client& c, RejectReason reason, const std::string& detail);
  // Out of the session: tell the others, free its cells and locks. The connection may linger.
  void dropFromSession(Client& c);
  void setPhase(Client& c, Phase phase, const std::string& detail = {});
  PlayerInfo infoOf(const Client& c) const;
  uint8_t freeSlot() const;
  Client* host();
  std::string waitingReason() const;

  void admitWaitingGuests();
  void startJoin(Client& guest);
  void requestSnapshot();
  bool snapshotInFlight() const { return snap_.requested && !snap_.complete; }
  void snapshotFailed(const std::string& reason);
  void startStreaming(Client& guest);
  void finishLoading(Client& guest, uint64_t seq);
  void resetWorld();
  void leaveLive(Client& c);
  void applyOwnerChanges(const std::vector<CellAuthority::Change>& changes);
  void releaseLocks(uint8_t slot);
  void releaseTalks(uint8_t slot);
  void leaveParty(uint8_t slot, bool broadcastUpdate);
  PartyMsg buildPartySync() const;
  void broadcastPartySync();
  void sendLiveSnapshotTo(const Client& c);
  void handleTalk(Client& c, Talk m);
  void handleParty(Client& c, const PartyMsg& m);

  ServerConfig config_;
  Transport& transport_;
  std::map<PeerId, Client> clients_;
  std::optional<PeerId> hostPeer_;
  HostStatus hostStatus_{};
  uint32_t nextJoinOrder_ = 1;
  uint64_t now_ = 0;

  struct Snapshot {
    uint32_t transferId = 0;
    bool requested = false;
    bool receiving = false;
    bool complete = false;
    uint64_t seq = 0;
    uint32_t size = 0;
    uint32_t crc = 0;
    std::shared_ptr<std::vector<uint8_t>> data;
  } snap_;
  uint32_t nextTransfer_ = 1;
  uint32_t snapshotFailures_ = 0;
  uint64_t retryAt_ = 0;

  struct ActiveTalk {
    uint8_t slot = kNoSlot;
    std::string npcName;
  };

  EventLog log_;
  CellAuthority cells_;
  std::map<uint32_t, uint8_t> locks_;
  std::map<uint8_t, PlayerLook> looks_;
  std::map<uint32_t, ActiveTalk> talks_;
  std::map<uint8_t, uint8_t> parties_;         // slot -> partyId (0 = solo, else leader slot)
  std::map<uint8_t, uint8_t> pendingInvites_;  // targetSlot -> leaderSlot
  PlayerStore store_;
  ServerStats stats_;
};

}  // namespace fo3coop::server
