#include "deaths.h"

#include "combat.h"
#include "fo3coop/log.h"
#include "game.h"

using namespace fo3coop;

namespace {

// A corpse is announced within this long of falling; an announced death happens here on the next
// frame.
constexpr uint64_t kScanIntervalMs = 100;
constexpr uint64_t kRetryMs = 1000;
constexpr uint8_t kMaxTries = 3;
constexpr size_t kScanMax = 512;

}  // namespace

void SharedDeaths::frame(uint64_t nowMs, bool active, uint8_t mySlot, uint32_t localDialogNpc, const PuppetRefFn& puppetRefOf,
                         const ProposeFn& propose) {
  if (!active) return;
  if (nowMs - lastScanAt_ >= kScanIntervalMs) {
    lastScanAt_ = nowMs;
    scan(propose);
  }
  if (!tracker_.pending().empty()) enforce(nowMs, mySlot, localDialogNpc, puppetRefOf);
}

void SharedDeaths::scan(const ProposeFn& propose) {
  static uint32_t dead[kScanMax];  // main thread only
  const size_t found = game::readCellDead(dead, kScanMax);
  for (size_t i = 0; i < found; ++i) {
    if (!tracker_.observeDead(dead[i])) continue;
    // The host knows who landed the last hit on the NPCs it drives; elsewhere nobody is credited.
    const uint8_t killer = combat::lastAttacker(dead[i]);
    LOG_INFO("deaths: %08X is dead here (killer: slot %u): announcing it", dead[i], killer);
    if (propose) propose(EventKind::ActorDead, ActorDeadEvent{dead[i], killer}.encode());
  }
}

void SharedDeaths::enforce(uint64_t nowMs, uint8_t mySlot, uint32_t localDialogNpc, const PuppetRefFn& puppetRefOf) {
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
    // The kill is ours (XP, karma) when we landed the last hit; that teammate's puppet's otherwise.
    const uint8_t killerSlot = tracker_.killer(refId);
    void* killer = nullptr;
    if (killerSlot != kNoSlot && killerSlot == mySlot)
      killer = game::playerRef();
    else if (killerSlot != kNoSlot && puppetRefOf)
      killer = game::findRef(puppetRefOf(killerSlot));
    const bool killed = game::killActor(ref, killer);
    if (killed || a.tries >= kMaxTries) {
      tracker_.settle(refId);
      attempts_.erase(refId);
    }
    LOG_INFO("deaths: %08X is dead in another world (killer: %s): %s", refId,
             killerSlot == kNoSlot ? "nobody" : (killerSlot == mySlot ? "us" : (killer ? "a teammate" : "a teammate not here")),
             killed ? "dead here too" : (a.tries >= kMaxTries ? "could not kill it here, giving up" : "could not kill it here yet"));
  }
}

void SharedDeaths::onEvent(const EventCommit& e, uint8_t mySlot) {
  ActorDeadEvent d;
  if (!ActorDeadEvent::decode(e.payload, d)) return;
  if (tracker_.committed(d.refId, e.origin == mySlot, d.killer) && e.origin != mySlot)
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
}
