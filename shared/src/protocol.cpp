#include "fo3coop/protocol.h"

#include <algorithm>

namespace fo3coop {

void PlayerInfo::write(ByteWriter& w) const {
  w.u8(slot);
  w.boolean(isHost);
  w.str(playerId);
  w.str(name);
}
bool PlayerInfo::read(ByteReader& r) {
  return r.u8(slot) && r.boolean(isHost) && r.str(playerId, kMaxIdLen) && r.str(name, kMaxNameLen);
}

void Hello::write(ByteWriter& w) const {
  w.u16(protocol);
  w.str(modVersion);
  w.u8(static_cast<uint8_t>(role));
  w.str(hostToken);
  w.str(playerId);
  w.str(playerName);
  compat.write(w);
}
bool Hello::read(ByteReader& r) {
  uint8_t rl = 0;
  if (!r.u16(protocol) || !r.str(modVersion, 32) || !r.u8(rl)) return false;
  if (rl > static_cast<uint8_t>(Role::Host)) return false;
  role = static_cast<Role>(rl);
  return r.str(hostToken, kMaxTokenLen) && r.str(playerId, kMaxIdLen) && r.str(playerName, kMaxNameLen) && compat.read(r);
}

void Welcome::write(ByteWriter& w) const {
  w.u8(slot);
  w.u8(static_cast<uint8_t>(players.size()));
  for (const auto& p : players) p.write(w);
}
bool Welcome::read(ByteReader& r) {
  uint8_t n = 0;
  if (!r.u8(slot) || !r.u8(n) || n > kMaxPlayers) return false;
  players.assign(n, {});
  for (auto& p : players)
    if (!p.read(r)) return false;
  return true;
}

void Reject::write(ByteWriter& w) const {
  w.u8(static_cast<uint8_t>(reason));
  w.str(detail);
}
bool Reject::read(ByteReader& r) {
  uint8_t v = 0;
  if (!r.u8(v)) return false;
  reason = static_cast<RejectReason>(v);
  return r.str(detail, kMaxDetailLen);
}

void SessionState::write(ByteWriter& w) const {
  w.u8(static_cast<uint8_t>(phase));
  w.str(detail);
}
bool SessionState::read(ByteReader& r) {
  uint8_t v = 0;
  if (!r.u8(v) || v > static_cast<uint8_t>(Phase::Ended)) return false;
  phase = static_cast<Phase>(v);
  return r.str(detail, kMaxDetailLen);
}

void HostStatus::write(ByteWriter& w) const {
  w.boolean(inWorld);
  w.boolean(acceptsGuests);
  w.boolean(worldSync);
  w.str(worldId);
}
bool HostStatus::read(ByteReader& r) {
  return r.boolean(inWorld) && r.boolean(acceptsGuests) && r.boolean(worldSync) && r.str(worldId, kMaxIdLen);
}

void SnapshotBegin::write(ByteWriter& w) const {
  w.u32(transferId);
  w.u64(seq);
  w.u32(size);
  w.u32(crc);
}
bool SnapshotBegin::read(ByteReader& r) { return r.u32(transferId) && r.u64(seq) && r.u32(size) && r.u32(crc); }

void SnapshotChunk::write(ByteWriter& w) const {
  w.u32(transferId);
  w.u32(offset);
  w.blob(data);
}
bool SnapshotChunk::read(ByteReader& r) { return r.u32(transferId) && r.u32(offset) && r.blob(data, kSnapshotChunk); }

void SnapshotAbort::write(ByteWriter& w) const {
  w.u32(transferId);
  w.str(reason);
}
bool SnapshotAbort::read(ByteReader& r) { return r.u32(transferId) && r.str(reason, kMaxDetailLen); }

void EventPropose::write(ByteWriter& w) const {
  w.u16(kind);
  w.blob(payload);
}
bool EventPropose::read(ByteReader& r) { return r.u16(kind) && r.blob(payload, kMaxEventPayload); }

void EventCommit::write(ByteWriter& w) const {
  w.u64(seq);
  w.u8(origin);
  w.u16(kind);
  w.blob(payload);
}
bool EventCommit::read(ByteReader& r) {
  return r.u64(seq) && r.u8(origin) && r.u16(kind) && r.blob(payload, kMaxEventPayload);
}

void ContainerGrant::write(ByteWriter& w) const {
  w.u32(ref);
  w.boolean(granted);
  w.u8(holder);
}
bool ContainerGrant::read(ByteReader& r) { return r.u32(ref) && r.boolean(granted) && r.u8(holder); }

void CellPresence::write(ByteWriter& w) const {
  w.boolean(paused);
  w.u8(static_cast<uint8_t>(cells.size()));
  for (uint32_t c : cells) w.u32(c);
}
bool CellPresence::read(ByteReader& r) {
  uint8_t n = 0;
  if (!r.boolean(paused) || !r.u8(n) || n > kMaxCells) return false;
  cells.assign(n, 0);
  for (auto& c : cells)
    if (!r.u32(c)) return false;
  return true;
}

void CellOwner::write(ByteWriter& w) const {
  w.u32(cell);
  w.u8(owner);
}
bool CellOwner::read(ByteReader& r) { return r.u32(cell) && r.u8(owner); }

void PlayerState::write(ByteWriter& w) const {
  w.u8(slot);
  w.u32(timeMs);
  w.u32(worldspace);
  w.u32(cell);
  for (float f : pos) w.f32(f);
  w.f32(rotX);
  w.f32(rotZ);
  w.u16(moveFlags);
  w.u8(weaponState);
  w.u8(health);
  w.u8(flags);
  w.u8(weaponAction);
  w.u8(weaponActionSeq);
}
bool PlayerState::read(ByteReader& r) {
  return r.u8(slot) && r.u32(timeMs) && r.u32(worldspace) && r.u32(cell) && r.f32(pos[0]) && r.f32(pos[1]) && r.f32(pos[2]) &&
         r.f32(rotX) && r.f32(rotZ) && r.u16(moveFlags) && r.u8(weaponState) && r.u8(health) && r.u8(flags) && r.u8(weaponAction) &&
         r.u8(weaponActionSeq);
}

namespace {

template <class T, class WriteOne>
void writeList(ByteWriter& w, const std::vector<T>& v, WriteOne one) {
  w.u8(static_cast<uint8_t>(v.size()));
  for (const T& x : v) one(x);
}

template <class T, class ReadOne>
bool readList(ByteReader& r, std::vector<T>& v, size_t max, ReadOne one) {
  uint8_t n = 0;
  if (!r.u8(n) || n > max) return false;
  v.assign(n, T{});
  for (T& x : v)
    if (!one(x)) return false;
  return true;
}

}  // namespace

void PlayerLook::write(ByteWriter& w) const {
  w.u8(slot);
  w.boolean(female);
  w.u32(race);
  w.u32(hair);
  w.u32(eyes);
  w.u32(hairColor);
  w.f32(hairLength);
  w.f32(height);
  w.f32(weight);
  w.f32(scale);
  writeList(w, headParts, [&](uint32_t x) { w.u32(x); });
  writeList(w, faceGeometry, [&](float x) { w.f32(x); });
  writeList(w, faceAsymmetry, [&](float x) { w.f32(x); });
  writeList(w, faceTexture, [&](float x) { w.f32(x); });
  writeList(w, equipped, [&](uint32_t x) { w.u32(x); });
  w.u32(pillColor);
}
bool PlayerLook::read(ByteReader& r) {
  return r.u8(slot) && r.boolean(female) && r.u32(race) && r.u32(hair) && r.u32(eyes) && r.u32(hairColor) && r.f32(hairLength) &&
         r.f32(height) && r.f32(weight) && r.f32(scale) && readList(r, headParts, kMaxLookForms, [&](uint32_t& x) { return r.u32(x); }) &&
         readList(r, faceGeometry, kMaxFaceValues, [&](float& x) { return r.f32(x); }) &&
         readList(r, faceAsymmetry, kMaxFaceValues, [&](float& x) { return r.f32(x); }) &&
         readList(r, faceTexture, kMaxFaceValues, [&](float& x) { return r.f32(x); }) &&
         readList(r, equipped, kMaxLookForms, [&](uint32_t& x) { return r.u32(x); }) && r.u32(pillColor);
}

void Talk::write(ByteWriter& w) const {
  w.u8(slot);
  w.u8(static_cast<uint8_t>(kind));
  w.u32(npc);
  w.u8(speaker);
  w.str(npcName);
  w.str(text);
}
bool Talk::read(ByteReader& r) {
  uint8_t k = 0;
  if (!r.u8(slot) || !r.u8(k) || k > static_cast<uint8_t>(TalkKind::Busy)) return false;
  kind = static_cast<TalkKind>(k);
  return r.u32(npc) && r.u8(speaker) && speaker <= 1 && r.str(npcName, kMaxNameLen * 2) && r.str(text, kMaxTalkText);
}

void NpcBatch::write(ByteWriter& w) const {
  w.u32(timeMs);
  w.u32(worldspace);
  w.u32(cell);
  const size_t n = (std::min)(npcs.size(), kMaxNpcBatch);
  w.u8(static_cast<uint8_t>(n));
  for (size_t i = 0; i < n; ++i) {
    const auto& npc = npcs[i];
    w.u32(npc.refId);
    for (float v : npc.pos) w.f32(v);
    w.f32(npc.rotX);
    w.f32(npc.rotZ);
    w.u16(npc.moveFlags);
    w.u8(npc.weaponState);
    w.u8(npc.flags);
    w.u16(npc.health);
    w.u8(npc.killer);
    w.u8(npc.weaponAction);
    w.u8(npc.weaponActionSeq);
    for (uint8_t l : npc.limbs) w.u8(l);
  }
}
bool NpcBatch::read(ByteReader& r) {
  if (!r.u32(timeMs) || !r.u32(worldspace) || !r.u32(cell)) return false;
  return readList(r, npcs, kMaxNpcBatch, [&](NpcPose& npc) {
    return r.u32(npc.refId) && r.f32(npc.pos[0]) && r.f32(npc.pos[1]) && r.f32(npc.pos[2]) && r.f32(npc.rotX) && r.f32(npc.rotZ) &&
           r.u16(npc.moveFlags) && r.u8(npc.weaponState) && r.u8(npc.flags) && r.u16(npc.health) && r.u8(npc.killer) &&
           r.u8(npc.weaponAction) && r.u8(npc.weaponActionSeq) && r.u8(npc.limbs[0]) && r.u8(npc.limbs[1]) && r.u8(npc.limbs[2]) &&
           r.u8(npc.limbs[3]) && r.u8(npc.limbs[4]) && r.u8(npc.limbs[5]) && r.u8(npc.limbs[6]);
  });
}

void PropMotion::write(ByteWriter& w) const {
  w.u8(slot);
  w.u32(timeMs);
  w.u32(worldspace);
  w.u32(cell);
  const size_t n = (std::min)(props.size(), kMaxPropMotion);
  w.u8(static_cast<uint8_t>(n));
  for (size_t i = 0; i < n; ++i) {
    w.u32(props[i].refId);
    for (float v : props[i].pos) w.f32(v);
    for (float v : props[i].rot) w.f32(v);
  }
}

bool PropMotion::read(ByteReader& r) {
  if (!r.u8(slot) || !r.u32(timeMs) || !r.u32(worldspace) || !r.u32(cell)) return false;
  return readList(r, props, kMaxPropMotion, [&](PropPose& p) {
    return r.u32(p.refId) && r.f32(p.pos[0]) && r.f32(p.pos[1]) && r.f32(p.pos[2]) && r.f32(p.rot[0]) && r.f32(p.rot[1]) && r.f32(p.rot[2]);
  });
}

void WorldClock::write(ByteWriter& w) const {
  w.f32(gameHour);
  w.f32(daysPassed);
  w.f32(timeScale);
  w.u32(worldspace);
  w.u32(weather);
}

bool WorldClock::read(ByteReader& r) {
  if (!r.f32(gameHour) || !r.f32(daysPassed) || !r.f32(timeScale) || !r.u32(worldspace) || !r.u32(weather)) return false;
  return gameHour >= 0.0f && gameHour <= 24.0f && daysPassed >= 0.0f && timeScale >= 0.0f && timeScale <= 10000.0f;
}

void CombatMsg::write(ByteWriter& w) const {
  w.u8(static_cast<uint8_t>(op));
  w.u8(fromSlot);
  w.u8(targetSlot);
  w.u32(ref);
  w.f32(health);
  w.f32(fatigue);
  w.u8(limb);
  w.f32(limbDamage);
  w.u8(flags);
}
bool CombatMsg::read(ByteReader& r) {
  uint8_t o = 0;
  if (!r.u8(o) || o > static_cast<uint8_t>(CombatOp::PlayerHit)) return false;
  op = static_cast<CombatOp>(o);
  if (!r.u8(fromSlot) || !r.u8(targetSlot) || !r.u32(ref) || !r.f32(health) || !r.f32(fatigue) || !r.u8(limb) || !r.f32(limbDamage) ||
      !r.u8(flags))
    return false;
  if (limb != kNoLimb && limb >= kLimbCount) return false;
  // NaN fails both comparisons: only finite, non-negative, bounded damage gets through.
  return health >= 0.0f && health <= kMaxHitDamage && fatigue >= 0.0f && fatigue <= kMaxHitDamage && limbDamage >= 0.0f &&
         limbDamage <= 1.0f;
}

void PartyMsg::write(ByteWriter& w) const {
  w.u8(static_cast<uint8_t>(op));
  w.u8(fromSlot);
  w.u8(targetSlot);
  const size_t n = (std::min)(members.size(), static_cast<size_t>(kMaxPlayers));
  w.u8(static_cast<uint8_t>(n));
  for (size_t i = 0; i < n; ++i) {
    w.u8(members[i].slot);
    w.u8(members[i].partyId);
  }
}
bool PartyMsg::read(ByteReader& r) {
  uint8_t o = 0;
  if (!r.u8(o) || o > static_cast<uint8_t>(PartyOp::Sync) || !r.u8(fromSlot) || !r.u8(targetSlot)) return false;
  op = static_cast<PartyOp>(o);
  return readList(r, members, kMaxPlayers, [&](PartyEntry& e) { return r.u8(e.slot) && r.u8(e.partyId); });
}

void InteractMsg::write(ByteWriter& w) const {
  w.u8(static_cast<uint8_t>(op));
  w.u8(fromSlot);
  w.u8(targetSlot);
  w.u32(tradeId);
  w.u32(static_cast<uint32_t>(caps));
  const size_t nGive = (std::min)(giveItems.size(), kMaxTradeItems);
  w.u8(static_cast<uint8_t>(nGive));
  for (size_t i = 0; i < nGive; ++i) {
    w.u32(giveItems[i].formId);
    w.u32(giveItems[i].count);
  }
  const size_t nTake = (std::min)(takeItems.size(), kMaxTradeItems);
  w.u8(static_cast<uint8_t>(nTake));
  for (size_t i = 0; i < nTake; ++i) {
    w.u32(takeItems[i].formId);
    w.u32(takeItems[i].count);
  }
}

bool InteractMsg::read(ByteReader& r) {
  uint8_t o = 0;
  uint32_t rawCaps = 0;
  if (!r.u8(o) || o > static_cast<uint8_t>(InteractOp::Revive) || !r.u8(fromSlot) || !r.u8(targetSlot) || !r.u32(tradeId) ||
      !r.u32(rawCaps))
    return false;
  op = static_cast<InteractOp>(o);
  caps = static_cast<int32_t>(rawCaps);
  auto readItem = [&](TradeItem& it) { return r.u32(it.formId) && r.u32(it.count); };
  return readList(r, giveItems, kMaxTradeItems, readItem) && readList(r, takeItems, kMaxTradeItems, readItem);
}

Channel channelOf(Msg m) {
  switch (m) {
    case Msg::Hello:
    case Msg::Welcome:
    case Msg::Reject:
    case Msg::PlayerJoined:
    case Msg::PlayerLeft:
    case Msg::SessionState:
    case Msg::HostStatus:
      return Channel::Control;
    case Msg::PlayerState:
    case Msg::NpcSync:
    case Msg::PropMotion:
    case Msg::WorldClock:
      return Channel::State;
    default:
      return Channel::World;
  }
}

const char* nameOf(RejectReason r) {
  switch (r) {
    case RejectReason::ProtocolMismatch: return "protocol-mismatch";
    case RejectReason::Incompatible: return "incompatible";
    case RejectReason::Full: return "full";
    case RejectReason::BadHostToken: return "bad-host-token";
    case RejectReason::HostAlreadyPresent: return "host-already-present";
    case RejectReason::AlreadyConnected: return "already-connected";
    case RejectReason::Malformed: return "malformed";
  }
  return "unknown";
}

const char* nameOf(Phase p) {
  switch (p) {
    case Phase::Handshake: return "handshake";
    case Phase::Waiting: return "waiting";
    case Phase::Transfer: return "transfer";
    case Phase::Loading: return "loading";
    case Phase::CatchUp: return "catch-up";
    case Phase::Live: return "live";
    case Phase::Ended: return "ended";
  }
  return "unknown";
}

}  // namespace fo3coop
