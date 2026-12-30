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
// A corpse put where it rests in another world is let down from this much higher, so the parts of
// a body that lies otherwise here drop onto the floor instead of starting inside it.
constexpr float kCorpseLiftUnits = 12.0f;

bool inSpace(const game::PropReading& r, uint32_t worldspace, uint32_t cell) {
  return worldspace ? r.worldspaceId == worldspace : (r.worldspaceId == 0 && r.cellId == cell);
}

const char* kindOf(const game::PropReading& r) { return r.corpse ? "corpses" : "props"; }

// Any change worth sending: a tenth of a unit, or a hundredth of a radian (a ball rolling in place).
bool movedFrom(const PropPlace& a, const PropPlace& b) {
  if (a.cell != b.cell || a.worldspace != b.worldspace) return true;
  for (int i = 0; i < 3; ++i)
    if (std::fabs(a.pos[i] - b.pos[i]) > 0.1f || std::fabs(a.rot[i] - b.rot[i]) > 0.01f) return true;
  return false;
}

// Where a scanned object is: where its 3D is when the reference's own position lags behind it by
// more than a reading's noise (an object we placed while following another world's copy may stop
// updating its reference while the physics still moves it), else the reference. A corpse is
// always where its body is.
PropPlace placeOf(const game::PropReading& r, bool* fromNode) {
  PropPlace p;
  p.cell = r.cellId;
  p.worldspace = r.worldspaceId;
  float dsq = 0;
  for (int i = 0; i < 3; ++i) {
    const float d = r.nodePos[i] - r.pos[i];
    dsq += d * d;
  }
  *fromNode = r.hasNodePos && (r.corpse || dsq > PropTracker::kStillUnits * PropTracker::kStillUnits);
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
    const game::PropReading& r = props[i];
    bool fromNode = false;
    const PropPlace place = placeOf(r, &fromNode);
    if (fromNode && !r.corpse && nodeLogged_.insert(r.refId).second)
      LOG_INFO("props: %08X is drawn at (%.0f, %.0f, %.0f) but its reference says (%.0f, %.0f, %.0f): reading where it is drawn", r.refId,
               r.nodePos[0], r.nodePos[1], r.nodePos[2], r.pos[0], r.pos[1], r.pos[2]);
    const bool rested = tracker_.observe(r.refId, place, nowMs);
    if (tracker_.movingHere(r.refId) && !following_.count(r.refId)) {
      auto [it, fresh] = streaming_.try_emplace(r.refId);
      it->second.movedAt = nowMs;
      if (fresh) {
        it->second.last = place;
        // For a corpse, whether its reference follows the body that someone drags (RE).
        if (r.corpse)
          LOG_INFO("corpses: %08X is moving here (body at (%.0f, %.0f, %.0f), its reference at (%.0f, %.0f, %.0f)): showing it to the others",
                   r.refId, place.pos[0], place.pos[1], place.pos[2], r.pos[0], r.pos[1], r.pos[2]);
        else
          LOG_INFO("props: %08X is moving here: showing it to the others", r.refId);
      }
    }
    if (!rested) continue;
    ++announced;
    if (r.corpse)
      LOG_INFO("corpses: %08X came to rest at (%.0f, %.0f, %.0f) here, its reference at (%.0f, %.0f, %.0f): announcing it", r.refId,
               place.pos[0], place.pos[1], place.pos[2], r.pos[0], r.pos[1], r.pos[2]);
    else
      LOG_INFO("props: %08X came to rest at (%.0f, %.0f, %.0f) here: announcing it", r.refId, place.pos[0], place.pos[1], place.pos[2]);
    if (propose) propose(EventKind::PropRest, PropRestEvent{r.refId, place}.encode());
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
    // When it loads; an actor, once it is a corpse here too.
    if (!ref || !game::readProp(ref, cur)) continue;
    bool fromNode = false;
    const PropPlace here = placeOf(cur, &fromNode);
    const bool sameSpace = want.worldspace ? want.worldspace == here.worldspace : (here.worldspace == 0 && want.cell == here.cell);
    if (!sameSpace) {  // a script took it somewhere else in this world: not ours to undo
      tracker_.settle(refId);
      tries_.erase(refId);
      continue;
    }
    // A body we moved is judged once it rests again: its ragdoll may still pull it back.
    if (cur.corpse && tries_.count(refId) && tracker_.ours(refId)) continue;
    if (!PropTracker::apart(want, here)) {
      if (tries_.count(refId)) LOG_INFO("%s: %08X lies where it lies in the other world now", kindOf(cur), refId);
      tracker_.settle(refId);
      tries_.erase(refId);
      continue;
    }
    if (tracker_.ours(refId)) continue;  // still on its way from our last move
    if (cur.corpse && !tracker_.restedHere(refId)) continue;  // still falling here, or just loaded
    uint8_t& tries = tries_[refId];
    if (tries >= kMaxTries) {
      LOG_INFO("%s: %08X will not stay at (%.0f, %.0f, %.0f) here (it is at (%.0f, %.0f, %.0f)): left where it is", kindOf(cur), refId,
               want.pos[0], want.pos[1], want.pos[2], here.pos[0], here.pos[1], here.pos[2]);
      tracker_.settle(refId);
      tries_.erase(refId);
      continue;
    }
    ++tries;
    const bool done = place(refId, ref, cur, want, true);
    tracker_.moving(refId, nowMs);
    LOG_INFO("%s: %08X was moved in another world: %s", kindOf(cur), refId, done ? "moved here too" : "could not move it here");
  }
}

bool SharedProps::place(uint32_t refId, void* ref, const game::PropReading& cur, const PropPlace& want, bool resting) {
  if (!cur.corpse) return game::placeRef(ref, want.pos, want.rot);
  // The reference goes where the body has to go less the body's offset from it, measured when this
  // move began: if the body does not follow at once, the reference still ends up in one place.
  auto it = bodyOffsets_.find(refId);
  if (it == bodyOffsets_.end() || !tracker_.ours(refId))
    it = bodyOffsets_.insert_or_assign(refId, std::array<float, 3>{cur.nodePos[0] - cur.pos[0], cur.nodePos[1] - cur.pos[1],
                                                                    cur.nodePos[2] - cur.pos[2]})
             .first;
  float to[3];
  for (int i = 0; i < 3; ++i) to[i] = want.pos[i] - it->second[i];
  if (resting) to[2] += kCorpseLiftUnits;
  return game::placeRef(ref, to, cur.rot);  // never turned: that would swing the whole body around its reference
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
    game::PropReading cur;
    if (!ref || !game::readProp(ref, cur) || !inSpace(cur, f.worldspace, f.cell)) continue;
    if (cur.corpse && !tracker_.restedHere(refId) && !tracker_.ours(refId)) continue;  // still falling here
    PropPlace want;
    want.cell = f.cell;
    want.worldspace = f.worldspace;
    for (int i = 0; i < 3; ++i) want.pos[i] = fr.pos[i];
    want.rot[0] = fr.pitch;
    want.rot[1] = fr.roll;
    want.rot[2] = fr.yaw;
    place(refId, ref, cur, want, false);
    tracker_.moving(refId, nowMs);  // placed by us: not news here, and ours until it rests
    if (!f.placed) {
      f.placed = true;
      LOG_INFO("%s: %08X is moving in slot %u's world: following it", kindOf(cur), refId, f.slot);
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
  bodyOffsets_.clear();
}

void SharedProps::reset() {
  tracker_.reset();
  nodeLogged_.clear();
  tries_.clear();
  streaming_.clear();
  following_.clear();
  bodyOffsets_.clear();
  lastScanAt_ = 0;
  lastStreamAt_ = 0;
}
