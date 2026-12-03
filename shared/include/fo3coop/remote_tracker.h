#pragma once
#include <cstdint>

#include "fo3coop/motion.h"

namespace fo3coop {

// Two exterior cells: comfortably inside Fallout 3's loaded grid (uGridsToLoad 5).
inline constexpr float kExteriorReach = 8192.0f;

// True when `f` is in the same interior cell as the local player, or in the same exterior
// worldspace within `reach` game units.
inline bool isSameSpace(const MotionFrame& f, uint32_t myWorldspace, uint32_t myCell, const float myPos[3],
                        float reach = kExteriorReach) {
  if (!f.valid) return false;
  if (f.worldspace == 0 || myWorldspace == 0) {
    return f.worldspace == myWorldspace && f.cell != 0 && f.cell == myCell;
  }
  if (f.worldspace != myWorldspace) return false;
  const float dx = f.pos[0] - myPos[0];
  const float dy = f.pos[1] - myPos[1];
  return dx * dx + dy * dy < reach * reach;
}

// Tracks the latest sampled MotionFrame for a remote player regardless of whether a local 3D
// puppet is spawned (i.e. even when the player is in another cell), and expires it after `lostMs`
// without state updates so departed/stalled players drop out of the Pip-Boy list and fast travel.
class RemoteLocation {
public:
  static constexpr uint64_t kDefaultLostMs = 10000;

  explicit RemoteLocation(uint64_t lostMs = kDefaultLostMs) : lostMs_(lostMs) {}

  void push(const MotionSample& s, uint64_t nowMs) {
    motion_.push(s, nowMs);
    lastStateAt_ = nowMs;
  }

  // Samples the motion buffer into `latest_`. Returns false when the player has timed out
  // (after `lostMs_` with no updates), clearing `latest_`.
  bool update(uint64_t nowMs) {
    if (lastStateAt_ && nowMs >= lastStateAt_ && nowMs - lastStateAt_ > lostMs_) {
      latest_ = {};
      return false;
    }
    const MotionFrame f = motion_.sample(nowMs);
    if (f.valid) latest_ = f;
    return true;
  }

  void clear() {
    motion_.clear();
    lastStateAt_ = 0;
    latest_ = {};
  }

  const MotionFrame& latest() const { return latest_; }
  bool hasLatest() const { return latest_.valid; }
  uint64_t lastStateAt() const { return lastStateAt_; }

private:
  uint64_t lostMs_;
  MotionBuffer motion_;
  uint64_t lastStateAt_ = 0;
  MotionFrame latest_;
};

}  // namespace fo3coop
