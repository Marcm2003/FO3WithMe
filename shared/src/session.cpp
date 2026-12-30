#include "fo3coop/session.h"

#include "fo3coop/crc32.h"
#include "fo3coop/log.h"

namespace fo3coop {

namespace {
// Keep at most this much of an upload queued in the link (≈ a quarter second over a slow relay).
constexpr uint32_t kUploadWindow = 256 * 1024;
}  // namespace

void ClientSession::onConnected(const Hello& hello) {
  connected_ = true;
  role_ = hello.role;
  send(hello);
}

void ClientSession::onDisconnected() {
  connected_ = false;
  upload_ = {};
  download_ = {};
  if (phase_ != Phase::Ended) {
    phase_ = Phase::Ended;
    hooks_.onPhase(Phase::Ended, rejected_ ? "" : "Lost the connection to the host");
  }
}

void ClientSession::onMessage(const std::vector<uint8_t>& data) {
  const auto type = peekType(data.data(), data.size());
  if (!type) return;
  bool ok = true;

  switch (*type) {
    case Msg::Welcome: {
      Welcome m;
      if (!(ok = decode(data, m))) break;
      welcomed_ = true;
      slot_ = m.slot;
      players_.clear();
      for (const auto& p : m.players) players_[p.slot] = p;
      hooks_.onWelcome(slot_, m.players);
      if (role_ == Role::Host && statusDirty_) {
        send(status_);
        statusDirty_ = false;
      }
      break;
    }
    case Msg::Reject: {
      Reject m;
      if (!(ok = decode(data, m))) break;
      rejected_ = true;
      hooks_.onRejected(m.reason, m.detail);
      break;
    }
    case Msg::PlayerJoined: {
      PlayerJoined m;
      if (!(ok = decode(data, m))) break;
      players_[m.player.slot] = m.player;
      hooks_.onPlayerJoined(m.player);
      break;
    }
    case Msg::PlayerLeft: {
      PlayerLeft m;
      if (!(ok = decode(data, m))) break;
      auto it = players_.find(m.slot);
      if (it != players_.end()) {
        const PlayerInfo gone = it->second;
        players_.erase(it);
        hooks_.onPlayerLeft(gone);
      }
      break;
    }
    case Msg::SessionState: {
      SessionState m;
      if (!(ok = decode(data, m))) break;
      phase_ = m.phase;
      if (m.phase == Phase::Waiting || m.phase == Phase::Ended) {
        // Whatever world we had is gone; the next one numbers its events from scratch.
        download_ = {};
        loadPending_ = false;
        if (role_ == Role::Guest) applied_ = 0;
      }
      hooks_.onPhase(m.phase, m.detail);
      break;
    }
    case Msg::SnapshotRequest: {
      SnapshotRequest m;
      if (!(ok = decode(data, m))) break;
      upload_ = {};
      hooks_.onSnapshotRequested(m.transferId);
      break;
    }
    case Msg::SnapshotBegin: {
      SnapshotBegin m;
      if (!(ok = decode(data, m))) break;
      if (m.size > kMaxSnapshotBytes) {
        ok = false;
        break;
      }
      download_ = {true, m.transferId, m.seq, m.size, m.crc, {}};
      download_.data.reserve(m.size);
      break;
    }
    case Msg::SnapshotChunk: {
      SnapshotChunk m;
      if (!(ok = decode(data, m))) break;
      if (!download_.active || m.transferId != download_.transferId || m.offset != download_.data.size() ||
          download_.data.size() + m.data.size() > download_.size) {
        ok = false;
        break;
      }
      download_.data.insert(download_.data.end(), m.data.begin(), m.data.end());
      break;
    }
    case Msg::SnapshotEnd: {
      SnapshotEnd m;
      if (!(ok = decode(data, m))) break;
      if (!download_.active || m.transferId != download_.transferId) {
        ok = false;
        break;
      }
      const bool intact = download_.data.size() == download_.size &&
                          crc32(download_.data.data(), download_.data.size()) == download_.crc;
      if (!intact) {
        LOG_ERROR("snapshot %u arrived damaged (%zu of %u bytes)", download_.transferId, download_.data.size(), download_.size);
        download_ = {};
        phase_ = Phase::Ended;
        hooks_.onPhase(Phase::Ended, "The host's world arrived damaged. Join again.");
        break;
      }
      loadPending_ = true;
      loadSeq_ = download_.seq;
      std::vector<uint8_t> world = std::move(download_.data);
      download_ = {};
      hooks_.onSnapshotReady(std::move(world), loadSeq_);
      break;
    }
    case Msg::SnapshotAbort: {
      SnapshotAbort m;
      if (!(ok = decode(data, m))) break;
      download_ = {};
      break;
    }
    case Msg::EventCommit: {
      EventCommit m;
      if (!(ok = decode(data, m))) break;
      if (m.seq <= applied_) break;  // already in our world (snapshot or earlier)
      if (applied_ != 0 && m.seq != applied_ + 1) {
        ++gaps_;
        LOG_ERROR("event gap: had %llu, got %llu", static_cast<unsigned long long>(applied_), static_cast<unsigned long long>(m.seq));
      }
      applied_ = m.seq;
      hooks_.onEvent(m);
      break;
    }
    case Msg::CatchUpDone: {
      CatchUpDone m;
      ok = decode(data, m);
      break;
    }
    case Msg::ContainerGrant: {
      ContainerGrant m;
      if (!(ok = decode(data, m))) break;
      hooks_.onContainerGrant(m);
      break;
    }
    case Msg::CellOwner: {
      CellOwner m;
      if (!(ok = decode(data, m))) break;
      hooks_.onCellOwner(m.cell, m.owner);
      break;
    }
    case Msg::PlayerState: {
      PlayerState m;
      if (!(ok = decode(data, m))) break;
      hooks_.onPlayerState(m);
      break;
    }
    case Msg::PlayerLook: {
      PlayerLook m;
      if (!(ok = decode(data, m))) break;
      hooks_.onPlayerLook(m);
      break;
    }
    case Msg::Talk: {
      Talk m;
      if (!(ok = decode(data, m))) break;
      hooks_.onTalk(m);
      break;
    }
    case Msg::NpcSync: {
      NpcBatch m;
      if (!(ok = decode(data, m))) break;
      hooks_.onNpcBatch(m);
      break;
    }
    case Msg::PropMotion: {
      PropMotion m;
      if (!(ok = decode(data, m))) break;
      hooks_.onPropMotion(m);
      break;
    }
    case Msg::WorldClock: {
      WorldClock m;
      if (!(ok = decode(data, m))) break;
      hooks_.onWorldClock(m);
      break;
    }
    case Msg::Party: {
      PartyMsg m;
      if (!(ok = decode(data, m))) break;
      hooks_.onParty(m);
      break;
    }
    case Msg::Interact: {
      InteractMsg m;
      if (!(ok = decode(data, m))) break;
      hooks_.onInteract(m);
      break;
    }
    case Msg::Combat: {
      CombatMsg m;
      if (!(ok = decode(data, m))) break;
      hooks_.onCombat(m);
      break;
    }
    default:
      ok = false;
      break;
  }

  if (!ok) {
    ++malformed_;
    LOG_WARN("dropped a malformed or unexpected message (type %u, %zu bytes)", static_cast<unsigned>(*type), data.size());
  }
}

void ClientSession::update() {
  if (!upload_.active) return;
  while (upload_.offset < upload_.data.size() && link_.queuedBytes() < kUploadWindow) {
    const uint32_t n = std::min<uint32_t>(kSnapshotChunk, static_cast<uint32_t>(upload_.data.size()) - upload_.offset);
    SnapshotChunk c{upload_.transferId, upload_.offset, {upload_.data.begin() + upload_.offset, upload_.data.begin() + upload_.offset + n}};
    send(c);
    upload_.offset += n;
  }
  if (upload_.offset == upload_.data.size()) {
    send(SnapshotEnd{upload_.transferId});
    LOG_INFO("snapshot %u uploaded (%zu bytes)", upload_.transferId, upload_.data.size());
    upload_ = {};
  }
}

void ClientSession::setHostStatus(const HostStatus& status) {
  if (status == status_ && !statusDirty_) return;
  // A different world (or none): the server restarts its event log, so do we.
  if (status.inWorld != status_.inWorld || status.worldId != status_.worldId || status.worldSync != status_.worldSync) applied_ = 0;
  status_ = status;
  if (connected_ && welcomed_) {
    send(status_);
    statusDirty_ = false;
  } else {
    statusDirty_ = true;
  }
}

void ClientSession::provideSnapshot(uint32_t transferId, std::vector<uint8_t> data, uint64_t seq) {
  if (data.size() > kMaxSnapshotBytes) {
    abortSnapshot(transferId, "The world save is larger than 64 MB");
    return;
  }
  const uint32_t crc = crc32(data.data(), data.size());
  send(SnapshotBegin{transferId, seq, static_cast<uint32_t>(data.size()), crc});
  upload_ = {true, transferId, std::move(data), 0};
  update();
}

void ClientSession::abortSnapshot(uint32_t transferId, const std::string& reason) {
  upload_ = {};
  send(SnapshotAbort{transferId, reason});
}

void ClientSession::snapshotLoaded() {
  if (!loadPending_) return;
  loadPending_ = false;
  applied_ = loadSeq_;
  send(Loaded{loadSeq_});
}

void ClientSession::sendPlayerState(const PlayerState& state) {
  if (phase_ == Phase::Live) send(state);
}

void ClientSession::sendPlayerLook(const PlayerLook& look) {
  if (phase_ == Phase::Live) send(look);
}

void ClientSession::sendTalk(const Talk& talk) {
  if (phase_ == Phase::Live) send(talk);
}

void ClientSession::sendNpcBatch(const NpcBatch& batch) {
  if (phase_ == Phase::Live && isHost()) send(batch);
}

void ClientSession::sendPropMotion(const PropMotion& motion) {
  if (phase_ == Phase::Live) send(motion);
}

void ClientSession::sendWorldClock(const WorldClock& clock) {
  if (phase_ == Phase::Live && isHost()) send(clock);
}

void ClientSession::sendParty(const PartyMsg& party) {
  if (phase_ == Phase::Live) send(party);
}

void ClientSession::sendInteract(const InteractMsg& msg) {
  if (phase_ == Phase::Live) send(msg);
}

void ClientSession::sendCombat(const CombatMsg& msg) {
  if (phase_ == Phase::Live) send(msg);
}

void ClientSession::proposeEvent(EventKind kind, std::vector<uint8_t> payload) {
  if (phase_ == Phase::Live) send(EventPropose{static_cast<uint16_t>(kind), std::move(payload)});
}

void ClientSession::openContainer(uint32_t ref) { send(ContainerOpen{ref}); }
void ClientSession::closeContainer(uint32_t ref) { send(ContainerClose{ref}); }

void ClientSession::setCellPresence(bool paused, std::vector<uint32_t> cells) {
  if (cells.size() > kMaxCells) cells.resize(kMaxCells);
  send(CellPresence{paused, std::move(cells)});
}

void ClientSession::sendCharacterRecord(std::vector<uint8_t> blob) {
  if (blob.size() <= kMaxRecordBytes) send(CharacterRecord{std::move(blob)});
}

}  // namespace fo3coop
