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
// Moving objects: sent this often while they move, and for a while after they stop, so the others
// end on the same pose. A followed one nobody has sent for this long is left to the rest event.
constexpr uint64_t kStreamMs = 50;
constexpr uint64_t kStreamTailMs = 600;
constexpr uint64_t kFollowMs = 1500;
// Following: shown this far behind the sender, and carried on past the last word for up to this.
constexpr uint32_t kFollowDelayMs = 100;
constexpr uint32_t kFollowExtrapolateMs = 200;

bool inSpace(const game::RefState& r, uint32_t worldspace, uint32_t cell) {
  return worldspace ? r.worldspaceId == worldspace : (r.worldspaceId == 0 && r.cellId == cell);
}

// Any change worth sending: a tenth of a unit, or a hundredth of a radian (a ball rolling in place).
bool movedFrom(const PropPlace& a, const PropPlace& b) {
  if (a.cell != b.cell || a.worldspace != b.worldspace) return true;
  for (int i = 0; i < 3; ++i)
    if (std::fabs(a.pos[i] - b.pos[i]) > 0.1f || std::fabs(a.rot[i] - b.rot[i]) > 0.01f) return true;
  return false;
}

// Where a scanned object is: where its 3D is when the reference's own position lags behind it by
// more than a reading's noise (an object we placed while following another world's copy may stop
// updating its reference while the physics still moves it), else the reference.
PropPlace placeOf(const game::PropReading& r, bool* fromNode) {
  PropPlace p;
  p.cell = r.cellId;
  p.worldspace = r.worldspaceId;
  float dsq = 0;
  for (int i = 0; i < 3; ++i) {
    const float d = r.nodePos[i] - r.pos[i];
    dsq += d * d;
  }
  *fromNode = r.hasNodePos && dsq > PropTracker::kStillUnits * PropTracker::kStillUnits;
  for (int i = 0; i < 3; ++i) {
    p.pos[i] = *fromNode ? r.nodePos[i] : r.pos[i];
    p.rot[i] = r.rot[i];
  }
  return p;
}

}  // namespace

void SharedProps::frame(uint64_t nowMs, bool active, const ProposeFn& propose, const MotionFn& sendMotion) {
  if (!active) {
    streaming_.clear();
    following_.clear();
    return;
  }
  if (nowMs - lastScanAt_ >= kScanIntervalMs) {
    lastScanAt_ = nowMs;
    scan(nowMs, propose);
  }
  if (!following_.empty()) follow(nowMs);
  if (!streaming_.empty() && nowMs - lastStreamAt_ >= kStreamMs) {
    lastStreamAt_ = nowMs;
    stream(nowMs, sendMotion);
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
    bool fromNode = false;
    const PropPlace place = placeOf(props[i], &fromNode);
    if (fromNode && nodeLogged_.insert(props[i].refId).second)
      LOG_INFO("props: %08X is drawn at (%.0f, %.0f, %.0f) but its reference says (%.0f, %.0f, %.0f): reading where it is drawn",
               props[i].refId, props[i].nodePos[0], props[i].nodePos[1], props[i].nodePos[2], props[i].pos[0], props[i].pos[1],
               props[i].pos[2]);
    const bool rested = tracker_.observe(props[i].refId, place, nowMs);
    if (tracker_.movingHere(props[i].refId) && !following_.count(props[i].refId)) {
      auto [it, fresh] = streaming_.try_emplace(props[i].refId);
      it->second.movedAt = nowMs;
      if (fresh) {
        it->second.last = place;
        LOG_INFO("props: %08X is moving here: showing it to the others", props[i].refId);
      }
    }
    if (!rested) continue;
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
    game::PropReading cur;
    if (!ref || !game::readProp(ref, cur)) continue;  // when it loads
    bool fromNode = false;
    const PropPlace here = placeOf(cur, &fromNode);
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

void SharedProps::stream(uint64_t nowMs, const MotionFn& sendMotion) {
  PropMotion m;
  m.timeMs = static_cast<uint32_t>(nowMs);
  bool haveSpace = false;
  for (auto it = streaming_.begin(); it != streaming_.end();) {
    const uint32_t refId = it->first;
    Streamed& st = it->second;
    void* ref = game::findRef(refId);
    game::PropReading cur;
    if (!ref || !game::readProp(ref, cur) || tracker_.ours(refId)) {
      it = streaming_.erase(it);  // picked up, unloaded, or we are placing it now
      continue;
    }
    bool fromNode = false;
    const PropPlace place = placeOf(cur, &fromNode);
    if (movedFrom(st.last, place)) {
      st.movedAt = nowMs;
    } else if (nowMs - st.movedAt >= kStreamTailMs) {
      LOG_INFO("props: %08X stopped moving here", refId);
      it = streaming_.erase(it);
      continue;
    }
    st.last = place;
    if (!haveSpace) {
      m.worldspace = cur.worldspaceId;
      m.cell = cur.cellId;
      haveSpace = true;
    }
    const bool here = m.worldspace ? cur.worldspaceId == m.worldspace : (cur.worldspaceId == 0 && cur.cellId == m.cell);
    if (here && m.props.size() < kMaxPropMotion) {
      PropPose pose;
      pose.refId = refId;
      for (int i = 0; i < 3; ++i) {
        pose.pos[i] = place.pos[i];
        pose.rot[i] = place.rot[i];
      }
      m.props.push_back(pose);
    }
    ++it;
  }
  if (!m.props.empty() && sendMotion) sendMotion(m);
}

void SharedProps::onMotion(const PropMotion& m, uint64_t nowMs) {
  for (const PropPose& p : m.props) {
    if (!PropTracker::shareable(p.refId) || streaming_.count(p.refId)) continue;  // we move it here: the rests decide
    auto [it, fresh] = following_.try_emplace(p.refId);
    Followed& f = it->second;
    if (fresh) {
      f.slot = m.slot;
      f.motion = MotionBuffer(kFollowDelayMs, kFollowExtrapolateMs);
    } else if (f.slot != m.slot) {
      continue;  // two players moving it at once: the first one we heard keeps it
    }
    f.worldspace = m.worldspace;
    f.cell = m.cell;
    f.heardAt = nowMs;
    MotionSample s;
    s.senderMs = m.timeMs;
    s.worldspace = m.worldspace;
    s.cell = m.cell;
    for (int i = 0; i < 3; ++i) s.pos[i] = p.pos[i];
    s.pitch = p.rot[0];
    s.roll = p.rot[1];
    s.yaw = p.rot[2];
    f.motion.push(s, nowMs);
  }
}

void SharedProps::follow(uint64_t nowMs) {
  for (auto it = following_.begin(); it != following_.end();) {
    const uint32_t refId = it->first;
    Followed& f = it->second;
    if (nowMs - f.heardAt >= kFollowMs) {
      if (f.placed) LOG_INFO("props: %08X stopped moving in slot %u's world", refId, f.slot);
      it = following_.erase(it);
      continue;
    }
    ++it;
    const MotionFrame fr = f.motion.sample(nowMs);
    void* ref = fr.valid ? game::findRef(refId) : nullptr;
    game::RefState cur;
    if (!ref || !game::readRef(ref, cur) || cur.disabled || !cur.loaded || !inSpace(cur, f.worldspace, f.cell)) continue;
    const float rot[3] = {fr.pitch, fr.roll, fr.yaw};
    tracker_.moving(refId, nowMs);  // placed by us: not news here, and ours until it rests
    game::placeRef(ref, fr.pos, rot);
    if (!f.placed) {
      f.placed = true;
      LOG_INFO("props: %08X is moving in slot %u's world: following it", refId, f.slot);
    }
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
  streaming_.clear();
  following_.clear();
}

void SharedProps::reset() {
  tracker_.reset();
  nodeLogged_.clear();
  tries_.clear();
  streaming_.clear();
  following_.clear();
  lastScanAt_ = 0;
  lastStreamAt_ = 0;
}
