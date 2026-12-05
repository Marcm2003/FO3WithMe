#include "doors.h"

#include "fo3coop/log.h"
#include "game.h"

using namespace fo3coop;

namespace {

constexpr uint64_t kScanIntervalMs = 500;
constexpr uint64_t kEnforceIntervalMs = 250;
// A door that will not move (a script keeps it shut here) is left alone after this many tries.
constexpr uint8_t kMaxTries = 2;
constexpr size_t kScanMax = 1024;

}  // namespace

void SharedDoors::frame(uint64_t nowMs, bool active, const ProposeFn& propose) {
  if (!active) return;
  if (nowMs - lastScanAt_ >= kScanIntervalMs) {
    lastScanAt_ = nowMs;
    scan(nowMs, propose);
  }
  if (nowMs - lastEnforceAt_ >= kEnforceIntervalMs) {
    lastEnforceAt_ = nowMs;
    enforce(nowMs);
  }
}

void SharedDoors::scan(uint64_t nowMs, const ProposeFn& propose) {
  static game::DoorReading doors[kScanMax];  // main thread only; too big for the stack
  const size_t found = game::readCellDoors(doors, kScanMax);
  for (size_t i = 0; i < found; ++i) {
    if (!tracker_.observe(doors[i].refId, doors[i].state, nowMs)) continue;
    const bool open = doors[i].state == DoorTracker::kOpen;
    LOG_INFO("doors: %08X %s here: announcing it", doors[i].refId, open ? "opened" : "closed");
    if (propose) propose(EventKind::DoorOpen, DoorOpenEvent{doors[i].refId, open}.encode());
  }
  tracker_.endScan();
}

void SharedDoors::enforce(uint64_t nowMs) {
  const auto& pending = tracker_.pending();
  for (auto it = pending.begin(); it != pending.end();) {
    const uint32_t refId = *it++;  // settle() erases the current element
    bool open = false;
    if (!tracker_.shared(refId, open)) {
      tracker_.settle(refId);
      continue;
    }
    void* ref = game::findRef(refId);
    game::RefState cur;
    if (!ref || !game::readRef(ref, cur) || cur.disabled || !cur.loaded) continue;  // when it loads
    const uint8_t state = game::doorOpenState(ref);
    if (state == 0) {  // not a door after all
      tracker_.settle(refId);
      tries_.erase(refId);
      continue;
    }
    if (state == DoorTracker::kOpening || state == DoorTracker::kClosing) continue;  // when it rests
    if ((state == DoorTracker::kOpen) == open) {
      tracker_.settle(refId);
      tries_.erase(refId);
      continue;
    }
    if (tracker_.busy(refId, nowMs)) continue;  // ours, still on its way
    uint8_t& tries = tries_[refId];
    if (tries >= kMaxTries) {
      LOG_INFO("doors: %08X will not %s here: left as it is", refId, open ? "open" : "close");
      tracker_.settle(refId);
      tries_.erase(refId);
      continue;
    }
    ++tries;
    tracker_.moving(refId, nowMs);
    const bool done = game::setDoorOpen(ref, open);
    LOG_INFO("doors: %08X was %s in another world: %s", refId, open ? "opened" : "closed",
             done ? (open ? "opening it here" : "closing it here") : "could not move it here");
  }
}

void SharedDoors::onEvent(const EventCommit& e, uint8_t mySlot) {
  DoorOpenEvent d;
  if (!DoorOpenEvent::decode(e.payload, d)) return;
  tracker_.committed(d.refId, d.open);
  tries_.erase(d.refId);
  if (e.origin != mySlot) LOG_INFO("doors: %08X %s in slot %u's world", d.refId, d.open ? "opened" : "closed", e.origin);
}

void SharedDoors::worldChanged() {
  tracker_.worldChanged();
  tries_.clear();
}

void SharedDoors::reset() {
  tracker_.reset();
  tries_.clear();
  lastScanAt_ = 0;
  lastEnforceAt_ = 0;
}
