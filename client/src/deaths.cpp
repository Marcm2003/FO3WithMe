#include "deaths.h"

#include "fo3coop/log.h"

using namespace fo3coop;

namespace {

constexpr uint64_t kScanIntervalMs = 500;
constexpr uint64_t kEnforceIntervalMs = 250;
constexpr uint64_t kRetryMs = 1000;
constexpr uint8_t kMaxTries = 3;
// More than one batch's worth: the living come first in the scan, and the corpses are what we want.
constexpr size_t kScanMax = 96;

}  // namespace

void SharedDeaths::frame(uint64_t nowMs, bool active, const game::PlayerSnapshot& me, uint32_t localDialogNpc, const ProposeFn& propose) {
  if (!active) return;
  if (nowMs - lastScanAt_ >= kScanIntervalMs) {
    lastScanAt_ = nowMs;
    scan(nowMs, me, propose);
  }
  if (nowMs - lastEnforceAt_ >= kEnforceIntervalMs) {
    lastEnforceAt_ = nowMs;
    enforce(nowMs, localDialogNpc);
  }
}

void SharedDeaths::scan(uint64_t nowMs, const game::PlayerSnapshot& me, const ProposeFn& propose) {
  NpcPose poses[kScanMax];
  const size_t found = game::readCellNpcs(me.pos, poses, kScanMax);
  for (size_t i = 0; i < found; ++i) {
    const uint32_t refId = poses[i].refId;
    if (!(poses[i].flags & npcflag::kDead)) {
      tracker_.observeAlive(refId);
      continue;
    }
    if (!tracker_.observeDead(refId, nowMs)) continue;
    LOG_INFO("deaths: %08X is dead here: announcing it", refId);
    if (propose) propose(EventKind::ActorDead, ActorDeadEvent{refId}.encode());
  }
}

void SharedDeaths::enforce(uint64_t nowMs, uint32_t localDialogNpc) {
  const auto& pending = tracker_.pending();
  for (auto it = pending.begin(); it != pending.end();) {
    const uint32_t refId = *it++;  // settle() erases the current element
    void* ref = game::findRef(refId);
    game::RefState cur;
    if (!ref || !game::readRef(ref, cur) || cur.disabled || !cur.loaded) continue;  // when it loads
    if (game::isActorDead(ref)) {
      tracker_.settle(refId);
      attempts_.erase(refId);
      continue;
    }
    if (game::isPlayerTeammate(ref)) {
      tracker_.settle(refId);
      LOG_INFO("deaths: %08X is dead in another world but our companion here: left alive", refId);
      continue;
    }
    if (refId == localDialogNpc) continue;  // not in the middle of our conversation
    Attempt& a = attempts_[refId];
    if (a.at && nowMs - a.at < kRetryMs) continue;
    ++a.tries;
    a.at = nowMs;
    const bool killed = game::killActor(ref, nullptr);
    if (killed || a.tries >= kMaxTries) {
      tracker_.settle(refId);
      attempts_.erase(refId);
    }
    LOG_INFO("deaths: %08X is dead in another world: %s", refId,
             killed ? "dead here too" : (a.tries >= kMaxTries ? "could not kill it here, giving up" : "could not kill it here yet"));
  }
}

void SharedDeaths::onEvent(const EventCommit& e, uint8_t mySlot) {
  ActorDeadEvent d;
  if (!ActorDeadEvent::decode(e.payload, d)) return;
  if (tracker_.committed(d.refId, e.origin == mySlot) && e.origin != mySlot)
    LOG_INFO("deaths: %08X died in slot %u's world", d.refId, e.origin);
}

void SharedDeaths::worldChanged() {
  tracker_.worldChanged();
  attempts_.clear();
}

void SharedDeaths::reset() {
  tracker_.reset();
  attempts_.clear();
  lastScanAt_ = 0;
  lastEnforceAt_ = 0;
}
