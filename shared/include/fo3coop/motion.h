#pragma once
#include <cstddef>
#include <cstdint>
#include <deque>

namespace fo3coop {

// One snapshot of a remote player, as sent ~20 times a second.
struct MotionSample {
  uint32_t senderMs = 0;  // the sender's clock (wraps every ~49 days; handled)
  uint32_t worldspace = 0;
  uint32_t cell = 0;
  float pos[3] = {0, 0, 0};
  float pitch = 0;  // radians
  float yaw = 0;    // radians
  float roll = 0;   // radians; props only (a player's is always 0)
  uint16_t moveFlags = 0;
  uint8_t weaponState = 0;
};

// What to show this frame.
struct MotionFrame {
  bool valid = false;
  uint32_t worldspace = 0;
  uint32_t cell = 0;
  float pos[3] = {0, 0, 0};
  float pitch = 0;
  float yaw = 0;
  float roll = 0;
  uint16_t moveFlags = 0;
  uint8_t weaponState = 0;
  bool extrapolated = false;  // ahead of the newest sample (packets late)
  bool stale = false;         // nothing new for longer than the extrapolation limit: holding still
};

// Turns 20 Hz snapshots into a smooth transform for every frame.
//
// The remote player is shown `delayMs` in the past on the *sender's* timeline, interpolating
// between the two samples around that moment, so network jitter does not reach the screen. The
// sender's clock is mapped to ours from arrival times (the fastest arrival is the best estimate of
// the offset; it may creep up slowly to follow clock drift), so no clock sync is needed. When
// packets are late it extrapolates from the last velocity for up to `maxExtrapolateMs`, then holds.
// A jump bigger than `teleportDistance`, or a change of cell or worldspace, is never interpolated
// across: the puppet snaps when the jump happened.
class MotionBuffer {
public:
  explicit MotionBuffer(uint32_t delayMs = 100, uint32_t maxExtrapolateMs = 250, float teleportDistance = 1024.0f);

  void push(const MotionSample& s, uint64_t localNowMs);
  MotionFrame sample(uint64_t localNowMs) const;
  void clear();
  size_t size() const { return samples_.size(); }

private:
  struct Entry {
    int64_t t = 0;  // unwrapped sender time, ms
    MotionSample s;
    bool jumpBefore = false;  // discontinuity between the previous entry and this one
  };

  int64_t unwrap(uint32_t senderMs);
  bool isJump(const MotionSample& a, const MotionSample& b) const;

  uint32_t delayMs_;
  uint32_t maxExtrapolateMs_;
  float teleportDistance_;

  std::deque<Entry> samples_;
  bool haveClock_ = false;
  uint32_t lastSenderMs_ = 0;
  int64_t unwrapped_ = 0;
  double offset_ = 0;  // local - sender, ms
  uint64_t lastPushLocal_ = 0;
};

}  // namespace fo3coop
