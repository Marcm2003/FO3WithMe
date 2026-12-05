#include "props.h"

#include <cmath>

#include "fo3coop/log.h"
#include "game.h"

using namespace fo3coop;

namespace {

// An object counts as at rest after PropTracker::kStillReadings scans without moving (half a
// second); an announced one moves here on the next frame.
constexpr uint64_t kScanIntervalMs = 250;
constexpr uint8_t kMaxTries = 2;
constexpr size_t kScanMax = 2048;
// A blast can scatter a room: the rest are announced over the next scans.
constexpr size_t kMaxAnnouncedPerScan = 16;

PropPlace placeOf(const game::PropReading& r) {
  PropPlace p;
  p.cell = r.cellId;
  p.worldspace = r.worldspaceId;
  for (int i = 0; i < 3; ++i) {
    p.pos[i] = r.pos[i];
    p.rot[i] = r.rot[i];
  }
  return p;
}

}  // namespace

void SharedProps::frame(uint64_t nowMs, bool active, const ProposeFn& propose) {
  if (!active) return;
  if (nowMs - lastScanAt_ >= kScanIntervalMs) {
    lastScanAt_ = nowMs;
    scan(nowMs, propose);
  }
  if (!tracker_.pending().empty()) enforce(nowMs);
}

void SharedProps::scan(uint64_t nowMs, const ProposeFn& propose) {
  static game::PropReading props[kScanMax];  // main thread only; too big for the stack
  const size_t found = game::readCellProps(props, kScanMax);
  size_t announced = 0;
  for (size_t i = 0; i < found; ++i) {
    // Over the cap the rest wait for the next scan, still news then.
    if (announced >= kMaxAnnouncedPerScan) {
      tracker_.keep(props[i].refId);
      continue;
    }
    const PropPlace place = placeOf(props[i]);
    if (!tracker_.observe(props[i].refId, place, nowMs)) continue;
    ++announced;
    LOG_INFO("props: %08X came to rest at (%.0f, %.0f, %.0f) here: announcing it", props[i].refId, place.pos[0], place.pos[1], place.pos[2]);
    if (propose) propose(EventKind::PropRest, PropRestEvent{props[i].refId, place}.encode());
  }
  tracker_.endScan();
}

void SharedProps::enforce(uint64_t nowMs) {
  const auto& pending = tracker_.pending();
  for (auto it = pending.begin(); it != pending.end();) {
    const uint32_t refId = *it++;  // settle() erases the current element
    PropPlace want;
    if (!tracker_.shared(refId, want)) {
      tracker_.settle(refId);
      continue;
    }
    void* ref = game::findRef(refId);
    game::RefState cur;
    if (!ref || !game::readRef(ref, cur) || cur.disabled || !cur.loaded) continue;  // when it loads
    PropPlace here;
    here.cell = cur.cellId;
    here.worldspace = cur.worldspaceId;
    for (int i = 0; i < 3; ++i) here.pos[i] = cur.pos[i];
    const bool sameSpace = want.worldspace ? want.worldspace == here.worldspace : (here.worldspace == 0 && want.cell == here.cell);
    if (!sameSpace) {  // a script took it somewhere else in this world: not ours to undo
      tracker_.settle(refId);
      tries_.erase(refId);
      continue;
    }
    if (!PropTracker::apart(want, here)) {
      tracker_.settle(refId);
      tries_.erase(refId);
      continue;
    }
    if (tracker_.ours(refId)) continue;  // still on its way from our last move
    uint8_t& tries = tries_[refId];
    if (tries >= kMaxTries) {
      LOG_INFO("props: %08X will not stay at (%.0f, %.0f, %.0f) here: left where it is", refId, want.pos[0], want.pos[1], want.pos[2]);
      tracker_.settle(refId);
      tries_.erase(refId);
      continue;
    }
    ++tries;
    tracker_.moving(refId, nowMs);
    const bool done = game::placeRef(ref, want.pos, want.rot);
    LOG_INFO("props: %08X was moved in another world: %s", refId, done ? "moved here too" : "could not move it here");
  }
}

void SharedProps::onEvent(const EventCommit& e, uint8_t mySlot) {
  PropRestEvent p;
  if (!PropRestEvent::decode(e.payload, p)) return;
  tracker_.committed(p.refId, p.place);
  tries_.erase(p.refId);
  (void)mySlot;
}

void SharedProps::worldChanged() {
  tracker_.worldChanged();
  tries_.clear();
}

void SharedProps::reset() {
  tracker_.reset();
  tries_.clear();
  lastScanAt_ = 0;
}
