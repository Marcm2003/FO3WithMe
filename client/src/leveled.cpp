#include "leveled.h"

#include "fo3coop/log.h"
#include "game.h"

using namespace fo3coop;

namespace {

// The host announces a pick within this long of the actor loading; the guest's game levels with
// it at once when it already knows it, else this long after it hears of it.
constexpr uint64_t kScanIntervalMs = 500;
constexpr uint64_t kTakeIntervalMs = 250;
constexpr size_t kScanMax = 1024;
// Leveled again at most this many per round: each one rebuilds an actor.
constexpr int kRelevelsPerRound = 4;

}  // namespace

void SharedLeveled::frame(uint64_t nowMs, bool active, bool isHost, uint32_t dialogNpc, const ProposeFn& propose,
                          const RebuiltFn& rebuilt) {
  logForced();
  if (!active) return;
  if (isHost) {
    tracker_.settleAll();  // the host only announces
    if (nowMs - lastScanAt_ >= kScanIntervalMs) {
      lastScanAt_ = nowMs;
      announce(propose);
    }
    return;
  }
  if (!tracker_.pending().empty() && nowMs - lastTakeAt_ >= kTakeIntervalMs) {
    lastTakeAt_ = nowMs;
    take(dialogNpc, rebuilt);
  }
}

void SharedLeveled::announce(const ProposeFn& propose) {
  static game::LeveledReading picks[kScanMax];  // main thread only; too big for the stack
  const size_t found = game::readCellLeveled(picks, kScanMax);
  for (size_t i = 0; i < found; ++i) {
    if (!tracker_.observe(picks[i].refId, picks[i].pick)) continue;
    LOG_INFO("leveled: %08X is %08X here: announcing it", picks[i].refId, picks[i].pick);
    if (propose) propose(EventKind::LeveledPick, LeveledPickEvent{picks[i].refId, picks[i].pick}.encode());
  }
}

void SharedLeveled::take(uint32_t dialogNpc, const RebuiltFn& rebuilt) {
  int relevels = 0;
  const auto& pending = tracker_.pending();
  for (auto it = pending.begin(); it != pending.end() && relevels < kRelevelsPerRound;) {
    const uint32_t refId = *it++;  // settle() erases the current element
    void* ref = game::findRef(refId);
    game::RefState cur;
    if (!ref || !game::readRef(ref, cur) || cur.disabled || !cur.loaded) continue;  // when it loads
    const uint32_t want = tracker_.pick(refId);
    const uint32_t have = game::leveledPick(ref);
    // In the world and not leveled: not a leveled actor in this world after all.
    if (!have || have == want) {
      tracker_.settle(refId);
      continue;
    }
    if (game::isActorDead(ref)) {
      LOG_INFO("leveled: %08X is %08X in the host's world, a corpse of %08X here: left as it is", refId, want, have);
      tracker_.settle(refId);
      continue;
    }
    if (refId == dialogNpc) continue;  // once the conversation ends
    if (game::isPlayerTeammate(ref)) {
      tracker_.settle(refId);
      continue;
    }
    ++relevels;
    const bool releveled = game::relevelActor(ref);
    if (releveled && rebuilt) rebuilt(refId);
    const bool done = releveled && game::leveledPick(ref) == want;
    LOG_INFO("leveled: %08X is %08X in the host's world, was %08X here: %s", refId, want, have,
             done ? "leveled again with the host's pick" : "could not level it again");
    tracker_.settle(refId);  // once: never a loop of actors leaving and coming back
  }
}

void SharedLeveled::logForced() {
  game::ForcedPick forced[64];  // as many as the game side keeps
  const size_t n = game::takeForcedPicks(forced, 64);
  for (size_t i = 0; i < n; ++i)
    LOG_INFO("leveled: %08X loaded as %08X, the host's pick (the roll here was %08X)", forced[i].refId, forced[i].pick, forced[i].rolled);
}

void SharedLeveled::onEvent(const EventCommit& e, bool isHost) {
  LeveledPickEvent ev;
  if (!LeveledPickEvent::decode(e.payload, ev)) return;
  if (!tracker_.committed(ev.refId, ev.pick) || isHost) return;
  game::setLeveledPick(ev.refId, ev.pick);
}

void SharedLeveled::worldChanged() {
  tracker_.worldChanged();
  lastScanAt_ = 0;
}

void SharedLeveled::reset() {
  tracker_.reset();
  game::clearLeveledPicks();
  lastScanAt_ = 0;
  lastTakeAt_ = 0;
}
