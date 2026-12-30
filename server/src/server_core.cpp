#include "server_core.h"

#include <algorithm>
#include <set>

#include "fo3coop/crc32.h"
#include "fo3coop/log.h"

namespace fo3coop::server {

namespace {

constexpr uint32_t kStreamWindow = 256 * 1024;
constexpr uint32_t kMaxSnapshotFailures = 3;
constexpr uint64_t kRetryDelayMs = 3000;

std::string joinLines(const std::vector<std::string>& lines) {
  std::string out;
  for (const auto& l : lines) {
    if (!out.empty()) out += '\n';
    out += l;
  }
  return out;
}

}  // namespace

ServerCore::ServerCore(ServerConfig config, Transport& transport)
    : config_(std::move(config)), transport_(transport), log_(config_.maxLogBytes), store_(config_.dataDir) {}

void ServerCore::onConnect(PeerId peer) {
  Client c;
  c.peer = peer;
  clients_[peer] = std::move(c);
  LOG_INFO("peer %u connected", peer);
}

void ServerCore::onReceive(PeerId peer, Channel ch, const std::vector<uint8_t>& data) {
  auto it = clients_.find(peer);
  if (it == clients_.end()) return;
  Client& c = it->second;
  if (c.closing) return;

  const auto type = peekType(data.data(), data.size());
  if (!type || channelOf(*type) != ch) {
    ++stats_.malformed;
    return;
  }
  if (!c.hello) {
    if (*type == Msg::Hello)
      handleHello(c, data);
    else
      reject(c, RejectReason::Malformed, "The first message must be a hello.");
    return;
  }

  bool ok = true;
  switch (*type) {
    case Msg::HostStatus: {
      HostStatus m;
      if (!(ok = c.isHost && decode(data, m))) break;
      handleHostStatus(c, m);
      break;
    }
    case Msg::SnapshotBegin: {
      SnapshotBegin m;
      if (!(ok = c.isHost && decode(data, m))) break;
      if (!snap_.requested || snap_.receiving || snap_.complete || m.transferId != snap_.transferId) break;  // stale
      if (m.size > kMaxSnapshotBytes) {
        snapshotFailed("the world save is larger than 64 MB");
        break;
      }
      if (m.seq > log_.lastSeq()) {
        snapshotFailed("the snapshot claims events the server never ordered");
        break;
      }
      snap_.receiving = true;
      snap_.seq = m.seq;
      snap_.size = m.size;
      snap_.crc = m.crc;
      snap_.data = std::make_shared<std::vector<uint8_t>>();
      snap_.data->reserve(m.size);
      break;
    }
    case Msg::SnapshotChunk: {
      SnapshotChunk m;
      if (!(ok = c.isHost && decode(data, m))) break;
      if (!snap_.receiving || m.transferId != snap_.transferId) break;
      if (m.offset != snap_.data->size() || snap_.data->size() + m.data.size() > snap_.size) {
        snapshotFailed("the snapshot's pieces arrived out of order");
        break;
      }
      snap_.data->insert(snap_.data->end(), m.data.begin(), m.data.end());
      break;
    }
    case Msg::SnapshotEnd: {
      SnapshotEnd m;
      if (!(ok = c.isHost && decode(data, m))) break;
      if (!snap_.receiving || m.transferId != snap_.transferId) break;
      if (snap_.data->size() != snap_.size || crc32(snap_.data->data(), snap_.data->size()) != snap_.crc) {
        snapshotFailed("the snapshot arrived damaged");
        break;
      }
      snap_.receiving = false;
      snap_.complete = true;
      snapshotFailures_ = 0;
      ++stats_.snapshotsReceived;
      LOG_INFO("snapshot %u complete: %u bytes at event %llu", snap_.transferId, snap_.size, static_cast<unsigned long long>(snap_.seq));
      // Events up to the snapshot are inside it. Keep them only if a guest is still on an older one.
      bool olderInUse = false;
      for (const auto& [p, g] : clients_)
        if ((g.streaming || g.phase == Phase::Loading) && g.snapshotSeq < snap_.seq) olderInUse = true;
      if (!olderInUse) log_.trimThrough(snap_.seq);
      for (auto& [p, g] : clients_)
        if (g.hello && !g.closing && g.phase == Phase::Transfer && !g.streaming) startStreaming(g);
      break;
    }
    case Msg::SnapshotAbort: {
      SnapshotAbort m;
      if (!(ok = c.isHost && decode(data, m))) break;
      if ((snap_.requested || snap_.receiving) && m.transferId == snap_.transferId) snapshotFailed(m.reason);
      break;
    }
    case Msg::Loaded: {
      Loaded m;
      if (!(ok = !c.isHost && decode(data, m))) break;
      finishLoading(c, m.seq);
      break;
    }
    case Msg::EventPropose: {
      EventPropose m;
      if (!(ok = decode(data, m) && m.kind <= kMaxEventKind)) break;
      if (c.phase != Phase::Live) break;
      EventCommit commit{0, c.slot, m.kind, m.payload};
      commit.seq = log_.append(c.slot, m.kind, std::move(m.payload));
      ++stats_.eventsCommitted;
      broadcast(commit, [](const Client& x) { return x.phase == Phase::Live; });
      break;
    }
    case Msg::ContainerOpen: {
      ContainerOpen m;
      if (!(ok = decode(data, m))) break;
      if (c.phase != Phase::Live) break;
      auto lock = locks_.find(m.ref);
      if (lock == locks_.end() || lock->second == c.slot) {
        locks_[m.ref] = c.slot;
        sendTo(c, ContainerGrant{m.ref, true, c.slot});
      } else {
        sendTo(c, ContainerGrant{m.ref, false, lock->second});
      }
      break;
    }
    case Msg::ContainerClose: {
      ContainerClose m;
      if (!(ok = decode(data, m))) break;
      auto lock = locks_.find(m.ref);
      if (lock != locks_.end() && lock->second == c.slot) locks_.erase(lock);
      break;
    }
    case Msg::CellPresence: {
      CellPresence m;
      if (!(ok = decode(data, m))) break;
      if (c.phase != Phase::Live) break;
      const std::set<uint32_t> before = cells_.cellsOf(c.slot);
      const auto changes = cells_.setPresence(c.slot, m.paused, m.cells);
      applyOwnerChanges(changes);
      // A cell this player just loaded whose owner did not change: tell them who it is.
      for (uint32_t cell : m.cells) {
        const bool announced = std::any_of(changes.begin(), changes.end(), [cell](const auto& ch) { return ch.cell == cell; });
        if (!before.count(cell) && !announced) sendTo(c, CellOwner{cell, cells_.ownerOf(cell)});
      }
      break;
    }
    case Msg::PlayerState: {
      PlayerState m;
      if (!(ok = decode(data, m))) break;
      if (c.phase != Phase::Live) break;
      m.slot = c.slot;
      const PeerId from = c.peer;
      broadcast(m, [from](const Client& x) { return x.phase == Phase::Live && x.peer != from; });
      break;
    }
    case Msg::PlayerLook: {
      PlayerLook m;
      if (!(ok = decode(data, m))) break;
      if (c.phase != Phase::Live) break;
      m.slot = c.slot;
      looks_[c.slot] = m;
      const PeerId from = c.peer;
      broadcast(m, [from](const Client& x) { return x.phase == Phase::Live && x.peer != from; });
      break;
    }
    case Msg::Talk: {
      Talk m;
      if (!(ok = decode(data, m) && m.kind != TalkKind::Busy)) break;
      if (c.phase != Phase::Live) break;
      handleTalk(c, std::move(m));
      break;
    }
    case Msg::NpcSync: {
      NpcBatch m;
      if (!(ok = c.isHost && decode(data, m))) break;
      if (c.phase != Phase::Live) break;
      const PeerId from = c.peer;
      broadcast(m, [from](const Client& x) { return x.phase == Phase::Live && x.peer != from; });
      break;
    }
    case Msg::WorldClock: {
      WorldClock m;
      if (!(ok = c.isHost && decode(data, m))) break;
      if (c.phase != Phase::Live) break;
      const PeerId from = c.peer;
      broadcast(m, [from](const Client& x) { return x.phase == Phase::Live && x.peer != from; });
      break;
    }
    case Msg::PropMotion: {
      PropMotion m;
      if (!(ok = decode(data, m))) break;
      if (c.phase != Phase::Live) break;
      m.slot = c.slot;
      const PeerId from = c.peer;
      broadcast(m, [from](const Client& x) { return x.phase == Phase::Live && x.peer != from; });
      break;
    }
    case Msg::Party: {
      PartyMsg m;
      if (!(ok = decode(data, m) && m.op != PartyOp::Sync)) break;
      if (c.phase != Phase::Live) break;
      handleParty(c, m);
      break;
    }
    case Msg::Interact: {
      InteractMsg m;
      if (!(ok = decode(data, m))) break;
      if (c.phase != Phase::Live) break;
      m.fromSlot = c.slot;
      const PeerId from = c.peer;
      if (m.targetSlot == kNoSlot) {
        broadcast(m, [from](const Client& x) { return x.phase == Phase::Live && x.peer != from; });
      } else if (m.targetSlot != c.slot) {
        for (auto& [p, dst] : clients_) {
          if (dst.phase == Phase::Live && dst.slot == m.targetSlot) {
            sendTo(dst, m);
            break;
          }
        }
      }
      break;
    }
    case Msg::Combat: {
      CombatMsg m;
      if (!(ok = decode(data, m))) break;
      if (c.phase != Phase::Live) break;
      m.fromSlot = c.slot;
      // NpcHit goes to the NPCs' authority (the host); PlayerHit to its victim, never back to the sender.
      const bool toHost = m.op == CombatOp::NpcHit;
      if (toHost && c.isHost) break;
      if (!toHost && (m.targetSlot == kNoSlot || m.targetSlot == c.slot)) break;
      for (auto& [p, dst] : clients_) {
        if (dst.phase != Phase::Live || dst.closing) continue;
        if (toHost ? dst.isHost : dst.slot == m.targetSlot) {
          sendTo(dst, m);
          break;
        }
      }
      break;
    }
    case Msg::CharacterRecord: {
      CharacterRecord m;
      if (!(ok = !c.isHost && decode(data, m))) break;
      if (hostStatus_.worldId.empty()) break;
      std::string error;
      if (!store_.save(hostStatus_.worldId, c.playerId, m.blob, &error)) LOG_ERROR("character record of %s: %s", c.name.c_str(), error.c_str());
      break;
    }
    default:
      ok = false;
      break;
  }
  if (!ok) {
    ++stats_.malformed;
    LOG_WARN("dropped a malformed or misplaced message (type %u) from slot %u", static_cast<unsigned>(*type), c.slot);
  }
}

void ServerCore::onDisconnect(PeerId peer) {
  auto it = clients_.find(peer);
  if (it == clients_.end()) return;
  if (it->second.hello && !it->second.closing) dropFromSession(it->second);
  const bool wasHost = hostPeer_ == peer;
  LOG_INFO("peer %u disconnected (slot %u%s)", peer, it->second.slot, wasHost ? ", host" : "");
  clients_.erase(it);

  if (wasHost) {
    hostPeer_.reset();
    hostStatus_ = {};
    resetWorld();
    for (auto& [p, g] : clients_) {
      if (g.closing) continue;
      setPhase(g, Phase::Ended, "The host left the game.");
      if (g.hello) dropFromSession(g);
      g.closing = true;
      transport_.disconnect(g.peer);
    }
  }
}

void ServerCore::tick(uint64_t nowMs) {
  now_ = nowMs;
  if (retryAt_ != 0 && now_ >= retryAt_) {
    retryAt_ = 0;
    const bool someoneWaits = std::any_of(clients_.begin(), clients_.end(), [](const auto& kv) {
      return kv.second.hello && !kv.second.closing && kv.second.phase == Phase::Transfer && !kv.second.streaming;
    });
    if (someoneWaits && !snapshotInFlight()) requestSnapshot();
  }

  for (auto& [peer, g] : clients_) {
    if (!g.streaming || g.closing) continue;
    const auto& bytes = *g.stream;
    while (g.streamOffset < bytes.size() && transport_.queuedBytes(peer) < kStreamWindow) {
      const uint32_t n = std::min<uint32_t>(kSnapshotChunk, static_cast<uint32_t>(bytes.size()) - g.streamOffset);
      sendTo(g, SnapshotChunk{g.streamTransfer, g.streamOffset, {bytes.begin() + g.streamOffset, bytes.begin() + g.streamOffset + n}});
      g.streamOffset += n;
    }
    if (g.streamOffset < bytes.size()) continue;
    sendTo(g, SnapshotEnd{g.streamTransfer});
    g.streaming = false;
    g.stream.reset();
    if (auto record = store_.load(hostStatus_.worldId, g.playerId)) sendTo(g, CharacterRecord{std::move(*record)});
    setPhase(g, Phase::Loading, "Loading the host's world");
  }
}

size_t ServerCore::playerCount() const {
  return static_cast<size_t>(std::count_if(clients_.begin(), clients_.end(), [](const auto& kv) { return kv.second.hello && !kv.second.closing; }));
}

std::optional<Phase> ServerCore::phaseOf(PeerId peer) const {
  auto it = clients_.find(peer);
  if (it == clients_.end()) return std::nullopt;
  return it->second.phase;
}

uint8_t ServerCore::slotOf(PeerId peer) const {
  auto it = clients_.find(peer);
  return it == clients_.end() ? kNoSlot : it->second.slot;
}

uint8_t ServerCore::containerHolder(uint32_t ref) const {
  auto it = locks_.find(ref);
  return it == locks_.end() ? kNoSlot : it->second;
}

uint8_t ServerCore::talkHolder(uint32_t npc) const {
  auto it = talks_.find(npc);
  return it == talks_.end() ? kNoSlot : it->second.slot;
}

// ——— handshake ———

void ServerCore::handleHello(Client& c, const std::vector<uint8_t>& data) {
  Hello m;
  if (!decode(data, m) || m.playerId.empty() || m.playerName.empty()) {
    reject(c, RejectReason::Malformed, "Your game sent a malformed hello.");
    return;
  }
  if (m.protocol != kProtocolVersion) {
    reject(c, RejectReason::ProtocolMismatch,
           "The host runs FO3 Co-op protocol " + std::to_string(kProtocolVersion) + " and you have " + std::to_string(m.protocol) +
               ". Update FO3 Co-op so both match.");
    return;
  }
  if (m.role == Role::Host) {
    if (config_.hostToken.empty() || m.hostToken != config_.hostToken) {
      reject(c, RejectReason::BadHostToken, "Only the host's own game can host this session.");
      return;
    }
    if (hostPeer_) {
      reject(c, RejectReason::HostAlreadyPresent, "This session already has a host.");
      return;
    }
  }
  for (const auto& [p, other] : clients_) {
    if (other.hello && !other.closing && other.playerId == m.playerId) {
      reject(c, RejectReason::AlreadyConnected, "You are already in this session from another game.");
      return;
    }
  }
  if (playerCount() >= config_.maxPlayers) {
    reject(c, RejectReason::Full, "The session is full (" + std::to_string(config_.maxPlayers) + " players).");
    return;
  }
  if (m.role == Role::Guest) {
    if (Client* h = host()) {
      const auto diff = compatDiff(h->compat, m.compat);
      if (!diff.empty()) {
        reject(c, RejectReason::Incompatible, joinLines(diff));
        return;
      }
    }
  }

  c.hello = true;
  c.isHost = m.role == Role::Host;
  c.slot = freeSlot();
  c.joinOrder = nextJoinOrder_++;
  c.playerId = m.playerId;
  c.name = m.playerName;
  c.compat = std::move(m.compat);
  cells_.addPlayer(c.slot, c.isHost, c.joinOrder);

  Welcome w;
  w.slot = c.slot;
  for (const auto& [p, x] : clients_)
    if (x.hello && !x.closing) w.players.push_back(infoOf(x));
  sendTo(c, w);
  const PeerId self = c.peer;
  broadcast(PlayerJoined{infoOf(c)}, [self](const Client& x) { return x.peer != self; });
  LOG_INFO("%s joined as slot %u (%s)", c.name.c_str(), c.slot, c.isHost ? "host" : "guest");

  if (c.isHost) {
    hostPeer_ = c.peer;
    for (auto& [p, g] : clients_) {
      if (!g.hello || g.closing || g.isHost) continue;
      const auto diff = compatDiff(c.compat, g.compat);
      if (!diff.empty()) reject(g, RejectReason::Incompatible, joinLines(diff));
    }
    setPhase(c, Phase::Waiting, "Load a save or start a new game to start hosting.");
  } else {
    setPhase(c, Phase::Waiting, waitingReason());
    admitWaitingGuests();
  }
}

void ServerCore::handleHostStatus(Client& c, const HostStatus& s) {
  const bool worldChanged = s.inWorld != hostStatus_.inWorld || s.worldId != hostStatus_.worldId || s.worldSync != hostStatus_.worldSync;
  hostStatus_ = s;
  if (worldChanged) {
    LOG_INFO("host world: %s, id '%s'%s", s.inWorld ? "in the world" : "at the main menu", s.worldId.c_str(), s.worldSync ? " (world sync)" : "");
    resetWorld();
    for (auto& [p, g] : clients_) {
      if (!g.hello || g.closing || g.isHost || g.phase == Phase::Waiting) continue;
      leaveLive(g);
      setPhase(g, Phase::Waiting, waitingReason());
    }
  }
  if (s.inWorld && c.phase != Phase::Live)
    setPhase(c, Phase::Live, "Hosting.");
  else if (!s.inWorld && c.phase != Phase::Waiting) {
    leaveLive(c);
    setPhase(c, Phase::Waiting, "Load a save or start a new game to start hosting.");
  }
  admitWaitingGuests();
}

void ServerCore::reject(Client& c, RejectReason reason, const std::string& detail) {
  LOG_INFO("rejecting peer %u (%s): %s", c.peer, nameOf(reason), detail.c_str());
  sendTo(c, Reject{reason, detail});
  if (c.hello) dropFromSession(c);
  c.closing = true;
  transport_.disconnect(c.peer);
}

void ServerCore::dropFromSession(Client& c) {
  leaveLive(c);
  applyOwnerChanges(cells_.removePlayer(c.slot));
  c.hello = false;  // out of every broadcast from here on
  broadcast(PlayerLeft{c.slot}, [](const Client&) { return true; });
}

void ServerCore::setPhase(Client& c, Phase phase, const std::string& detail) {
  const bool enteringLive = phase == Phase::Live && c.phase != Phase::Live;
  c.phase = phase;
  sendTo(c, SessionState{phase, detail});
  if (enteringLive) sendLiveSnapshotTo(c);
}

PlayerInfo ServerCore::infoOf(const Client& c) const { return {c.slot, c.isHost, c.playerId, c.name}; }

uint8_t ServerCore::freeSlot() const {
  std::set<uint8_t> used;
  for (const auto& [p, c] : clients_)
    if (c.hello && !c.closing) used.insert(c.slot);
  for (uint8_t s = 1; s <= kMaxPlayers; ++s)
    if (!used.count(s)) return s;
  return kNoSlot;
}

ServerCore::Client* ServerCore::host() {
  if (!hostPeer_) return nullptr;
  auto it = clients_.find(*hostPeer_);
  return it == clients_.end() ? nullptr : &it->second;
}

std::string ServerCore::waitingReason() const {
  if (!hostPeer_) return "Waiting for the host's game to connect.";
  if (!hostStatus_.inWorld) return "The host is at the main menu.";
  if (!hostStatus_.acceptsGuests) return "The host is still in Vault 101. You can join once they have left the vault.";
  return "Joining…";
}

// ——— joining ———

void ServerCore::admitWaitingGuests() {
  if (!hostPeer_ || !hostStatus_.inWorld || !hostStatus_.acceptsGuests) return;
  for (auto& [p, g] : clients_)
    if (g.hello && !g.closing && !g.isHost && g.phase == Phase::Waiting) startJoin(g);
}

void ServerCore::startJoin(Client& g) {
  if (!hostStatus_.worldSync) {
    setPhase(g, Phase::Live, "Connected. For now each of you plays in your own world.");
    return;
  }
  setPhase(g, Phase::Transfer, "Receiving the host's world");
  if (snap_.complete && log_.covers(snap_.seq)) {
    startStreaming(g);
  } else if (!snapshotInFlight() && retryAt_ == 0) {
    requestSnapshot();
  }
  // Otherwise a snapshot is already on its way; its SnapshotEnd starts this guest too.
}

void ServerCore::requestSnapshot() {
  Client* h = host();
  if (!h) return;
  snap_ = {};
  snap_.transferId = nextTransfer_++;
  snap_.requested = true;
  ++stats_.snapshotsRequested;
  sendTo(*h, SnapshotRequest{snap_.transferId});
  LOG_INFO("asked the host for snapshot %u", snap_.transferId);
}

void ServerCore::snapshotFailed(const std::string& reason) {
  LOG_WARN("snapshot %u failed: %s", snap_.transferId, reason.c_str());
  snap_ = {};
  if (++snapshotFailures_ < kMaxSnapshotFailures) {
    retryAt_ = now_ + kRetryDelayMs;
    return;
  }
  snapshotFailures_ = 0;
  for (auto& [p, g] : clients_)
    if (g.hello && !g.closing && g.phase == Phase::Transfer && !g.streaming)
      setPhase(g, Phase::Waiting, "The host could not send the world: " + reason);
}

void ServerCore::startStreaming(Client& g) {
  g.streaming = true;
  g.streamOffset = 0;
  g.stream = snap_.data;
  g.streamTransfer = snap_.transferId;
  g.snapshotSeq = snap_.seq;
  ++stats_.snapshotsServed;
  sendTo(g, SnapshotBegin{snap_.transferId, snap_.seq, snap_.size, snap_.crc});
}

void ServerCore::finishLoading(Client& g, uint64_t seq) {
  if (g.phase != Phase::Loading) return;
  if (seq != g.snapshotSeq || !log_.covers(seq)) {
    // Too far behind the log (or confused): start over from a fresh snapshot.
    LOG_WARN("%s loaded snapshot at %llu, which the log no longer covers; sending a new one", g.name.c_str(), static_cast<unsigned long long>(seq));
    setPhase(g, Phase::Transfer, "Catching up with the host's world");
    if (!snapshotInFlight()) requestSnapshot();
    return;
  }
  for (const LoggedEvent* e : log_.after(seq)) sendTo(g, EventCommit{e->seq, e->origin, e->kind, e->payload});
  sendTo(g, CatchUpDone{log_.lastSeq()});
  setPhase(g, Phase::Live, "In the host's world.");
}

void ServerCore::resetWorld() {
  log_.reset();
  snap_ = {};
  snapshotFailures_ = 0;
  retryAt_ = 0;
  locks_.clear();
  looks_.clear();
  talks_.clear();
  parties_.clear();
  pendingInvites_.clear();
  for (auto& [p, g] : clients_) {
    g.streaming = false;
    g.stream.reset();
  }
}

void ServerCore::leaveLive(Client& c) {
  c.streaming = false;
  c.stream.reset();
  applyOwnerChanges(cells_.setPresence(c.slot, false, {}));
  releaseLocks(c.slot);
  releaseTalks(c.slot);
  leaveParty(c.slot, true);
  looks_.erase(c.slot);
}

void ServerCore::applyOwnerChanges(const std::vector<CellAuthority::Change>& changes) {
  for (const auto& ch : changes) {
    std::set<uint8_t> audience;
    for (uint8_t s : cells_.playersWith(ch.cell)) audience.insert(s);
    if (ch.previous != kNoSlot) audience.insert(ch.previous);
    const auto bytes = encode(CellOwner{ch.cell, ch.owner});
    for (auto& [p, c] : clients_)
      if (c.hello && !c.closing && audience.count(c.slot)) transport_.send(p, Channel::World, bytes);
  }
}

void ServerCore::releaseLocks(uint8_t slot) {
  for (auto it = locks_.begin(); it != locks_.end();)
    it = it->second == slot ? locks_.erase(it) : std::next(it);
}

void ServerCore::releaseTalks(uint8_t slot) {
  for (auto it = talks_.begin(); it != talks_.end();) {
    if (it->second.slot == slot) {
      Talk end;
      end.slot = slot;
      end.kind = TalkKind::End;
      end.npc = it->first;
      broadcast(end, [slot](const Client& x) { return x.phase == Phase::Live && x.slot != slot; });
      it = talks_.erase(it);
    } else {
      ++it;
    }
  }
}

void ServerCore::sendLiveSnapshotTo(const Client& c) {
  for (const auto& [slot, look] : looks_) {
    if (slot != c.slot) sendTo(c, look);
  }
  for (const auto& [npc, active] : talks_) {
    if (active.slot == c.slot) continue;
    Talk t;
    t.slot = active.slot;
    t.kind = TalkKind::Begin;
    t.npc = npc;
    t.npcName = active.npcName;
    sendTo(c, t);
  }
  sendTo(c, buildPartySync());
}

PartyMsg ServerCore::buildPartySync() const {
  PartyMsg sync;
  sync.op = PartyOp::Sync;
  for (const auto& [slot, pid] : parties_) {
    if (pid != 0) sync.members.push_back({slot, pid});
  }
  return sync;
}

void ServerCore::broadcastPartySync() {
  const PartyMsg sync = buildPartySync();
  broadcast(sync, [](const Client& x) { return x.phase == Phase::Live; });
}

void ServerCore::leaveParty(uint8_t slot, bool broadcastUpdate) {
  for (auto it = pendingInvites_.begin(); it != pendingInvites_.end();) {
    if (it->first == slot || it->second == slot)
      it = pendingInvites_.erase(it);
    else
      ++it;
  }
  const auto it = parties_.find(slot);
  if (it == parties_.end() || it->second == 0) {
    parties_.erase(slot);
    return;
  }
  const uint8_t oldParty = it->second;
  parties_.erase(it);

  // If the leader left, promote the lowest-slot remaining member (if any) to lead the party.
  if (oldParty == slot) {
    uint8_t newLeader = kNoSlot;
    for (const auto& [s, pid] : parties_) {
      if (pid == oldParty) {
        newLeader = s;
        break;
      }
    }
    if (newLeader != kNoSlot) {
      for (auto& [s, pid] : parties_) {
        if (pid == oldParty) pid = newLeader;
      }
    }
  }
  if (broadcastUpdate) broadcastPartySync();
}

void ServerCore::handleParty(Client& c, const PartyMsg& m) {
  auto findLiveBySlot = [this](uint8_t slot) -> Client* {
    for (auto& [peer, cl] : clients_) {
      if (cl.hello && !cl.closing && cl.phase == Phase::Live && cl.slot == slot) return &cl;
    }
    return nullptr;
  };

  switch (m.op) {
    case PartyOp::Create: {
      leaveParty(c.slot, false);
      parties_[c.slot] = c.slot;
      broadcastPartySync();
      break;
    }
    case PartyOp::Invite: {
      if (m.targetSlot == kNoSlot || m.targetSlot == c.slot) return;
      Client* target = findLiveBySlot(m.targetSlot);
      if (!target) return;
      uint8_t& myParty = parties_[c.slot];
      if (myParty == 0) {
        myParty = c.slot;  // auto-create party when inviting someone while solo
        broadcastPartySync();
      }
      if (myParty != c.slot) return;  // only the party leader can invite
      if (parties_[m.targetSlot] == myParty) return;  // already in our party
      pendingInvites_[m.targetSlot] = c.slot;
      PartyMsg inv;
      inv.op = PartyOp::Invite;
      inv.fromSlot = c.slot;
      inv.targetSlot = m.targetSlot;
      sendTo(*target, inv);
      break;
    }
    case PartyOp::Accept: {
      const auto it = pendingInvites_.find(c.slot);
      if (it == pendingInvites_.end()) return;
      const uint8_t leader = m.targetSlot ? m.targetSlot : it->second;
      if (it->second != leader) return;
      pendingInvites_.erase(it);
      if (parties_[leader] != leader) return;  // leader no longer leads that party
      leaveParty(c.slot, false);
      parties_[c.slot] = leader;
      broadcastPartySync();
      break;
    }
    case PartyOp::Decline: {
      const auto it = pendingInvites_.find(c.slot);
      if (it == pendingInvites_.end()) return;
      const uint8_t leader = it->second;
      pendingInvites_.erase(it);
      if (Client* ldr = findLiveBySlot(leader)) {
        PartyMsg dec;
        dec.op = PartyOp::Decline;
        dec.fromSlot = c.slot;
        dec.targetSlot = leader;
        sendTo(*ldr, dec);
      }
      break;
    }
    case PartyOp::Leave: {
      leaveParty(c.slot, true);
      break;
    }
    case PartyOp::Kick: {
      if (m.targetSlot == kNoSlot || m.targetSlot == c.slot) return;
      if (parties_[c.slot] != c.slot) return;  // leader only
      if (parties_[m.targetSlot] != c.slot) return;
      parties_.erase(m.targetSlot);
      if (Client* target = findLiveBySlot(m.targetSlot)) {
        PartyMsg kicked;
        kicked.op = PartyOp::Kick;
        kicked.fromSlot = c.slot;
        kicked.targetSlot = m.targetSlot;
        sendTo(*target, kicked);
      }
      broadcastPartySync();
      break;
    }
    case PartyOp::Sync:
      break;
  }
}

void ServerCore::handleTalk(Client& c, Talk m) {
  if (m.npc == 0) return;
  const PeerId from = c.peer;
  switch (m.kind) {
    case TalkKind::Begin: {
      auto it = talks_.find(m.npc);
      if (it != talks_.end() && it->second.slot != c.slot) {
        Talk busy;
        busy.slot = it->second.slot;
        busy.kind = TalkKind::Busy;
        busy.npc = m.npc;
        busy.npcName = it->second.npcName;
        sendTo(c, busy);
        return;
      }
      // If this player was talking to another NPC, end that conversation cleanly first.
      for (auto prev = talks_.begin(); prev != talks_.end();) {
        if (prev->second.slot == c.slot && prev->first != m.npc) {
          Talk end;
          end.slot = c.slot;
          end.kind = TalkKind::End;
          end.npc = prev->first;
          broadcast(end, [from](const Client& x) { return x.phase == Phase::Live && x.peer != from; });
          prev = talks_.erase(prev);
        } else {
          ++prev;
        }
      }
      talks_[m.npc] = {c.slot, m.npcName};
      m.slot = c.slot;
      m.speaker = 0;
      m.text.clear();
      broadcast(m, [from](const Client& x) { return x.phase == Phase::Live && x.peer != from; });
      break;
    }
    case TalkKind::Line: {
      auto it = talks_.find(m.npc);
      if (it == talks_.end() || it->second.slot != c.slot) return;
      m.slot = c.slot;
      m.npcName.clear();
      broadcast(m, [from](const Client& x) { return x.phase == Phase::Live && x.peer != from; });
      break;
    }
    case TalkKind::End: {
      auto it = talks_.find(m.npc);
      if (it == talks_.end() || it->second.slot != c.slot) return;
      talks_.erase(it);
      m.slot = c.slot;
      m.speaker = 0;
      m.npcName.clear();
      m.text.clear();
      broadcast(m, [from](const Client& x) { return x.phase == Phase::Live && x.peer != from; });
      break;
    }
    case TalkKind::Busy:
      break;
  }
}

}  // namespace fo3coop::server
