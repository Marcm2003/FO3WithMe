#include "locks.h"

#include "fo3coop/log.h"
#include "game.h"

using namespace fo3coop;

namespace {

// A lock is announced within this long of opening; an announced one opens here on the next frame.
constexpr uint64_t kScanIntervalMs = 200;
constexpr size_t kScanMax = 1024;

}  // namespace

void SharedLocks::frame(uint64_t nowMs, bool active, const ProposeFn& propose) {
  if (!active) return;
  if (nowMs - lastScanAt_ >= kScanIntervalMs) {
    lastScanAt_ = nowMs;
    scan(propose);
  }
  if (!tracker_.pending().empty()) enforce();
}

void SharedLocks::scan(const ProposeFn& propose) {
  static game::LockReading locks[kScanMax];  // main thread only; too big for the stack
  const size_t found = game::readCellLocks(locks, kScanMax);
  for (size_t i = 0; i < found; ++i) {
    if (!tracker_.observe(locks[i].refId, locks[i].locked)) continue;
    LOG_INFO("locks: %08X unlocked here: announcing it", locks[i].refId);
    if (propose) propose(EventKind::Lock, LockEvent{locks[i].refId}.encode());
  }
  tracker_.endScan();
}

void SharedLocks::enforce() {
  const auto& pending = tracker_.pending();
  for (auto it = pending.begin(); it != pending.end();) {
    const uint32_t refId = *it++;  // settle() erases the current element
    void* ref = game::findRef(refId);
    game::RefState cur;
    if (!ref || !game::readRef(ref, cur) || cur.disabled || !cur.loaded) continue;  // when it loads
    if (game::lockState(ref) != 1) {  // unlocked here already, or no lock here after all
      tracker_.settle(refId);
      continue;
    }
    const bool done = game::unlockRef(ref) && game::lockState(ref) == 0;
    LOG_INFO("locks: %08X was unlocked in another world: %s", refId, done ? "unlocked here" : "could not unlock it here");
    tracker_.settle(refId);
  }
}

void SharedLocks::onEvent(const EventCommit& e, uint8_t mySlot) {
  LockEvent l;
  if (!LockEvent::decode(e.payload, l)) return;
  if (tracker_.committed(l.refId) && e.origin != mySlot) LOG_INFO("locks: %08X unlocked in slot %u's world", l.refId, e.origin);
}

void SharedLocks::worldChanged() { tracker_.worldChanged(); }

void SharedLocks::reset() {
  tracker_.reset();
  lastScanAt_ = 0;
}
