#include "fo3coop/motion.h"
#include "fo3coop/protocol.h"

#include <algorithm>
#include <cmath>

namespace fo3coop {
namespace {

constexpr float kPi = 3.14159265358979f;
constexpr size_t kMaxSamples = 64;
constexpr int64_t kKeepMs = 2000;            // history kept behind the render time
constexpr double kDriftAllowanceMsPerS = 2;  // how fast the offset may grow (receiver clock faster)

float wrapAngle(float a) {
  while (a > kPi) a -= 2 * kPi;
  while (a < -kPi) a += 2 * kPi;
  return a;
}

float lerpAngle(float a, float b, float t) { return wrapAngle(a + wrapAngle(b - a) * t); }

MotionFrame frameOf(const MotionSample& s) {
  MotionFrame f;
  f.valid = true;
  f.worldspace = s.worldspace;
  f.cell = s.cell;
  for (int i = 0; i < 3; ++i) f.pos[i] = s.pos[i];
  f.pitch = s.pitch;
  f.yaw = s.yaw;
  f.roll = s.roll;
  f.moveFlags = s.moveFlags;
  f.weaponState = s.weaponState;
  return f;
}

}  // namespace

MotionBuffer::MotionBuffer(uint32_t delayMs, uint32_t maxExtrapolateMs, float teleportDistance)
    : delayMs_(delayMs), maxExtrapolateMs_(maxExtrapolateMs), teleportDistance_(teleportDistance) {}

void MotionBuffer::clear() {
  samples_.clear();
  haveClock_ = false;
  lastSenderMs_ = 0;
  unwrapped_ = 0;
  offset_ = 0;
  lastPushLocal_ = 0;
}

int64_t MotionBuffer::unwrap(uint32_t senderMs) {
  if (!haveClock_) {
    lastSenderMs_ = senderMs;
    unwrapped_ = senderMs;
    return unwrapped_;
  }
  unwrapped_ += static_cast<int32_t>(senderMs - lastSenderMs_);  // signed difference survives the wrap
  lastSenderMs_ = senderMs;
  return unwrapped_;
}

bool MotionBuffer::isJump(const MotionSample& a, const MotionSample& b) const {
  if (a.worldspace != b.worldspace) return true;
  if (a.worldspace == 0 && a.cell != b.cell) return true;  // interiors: another cell is another place
  const float dx = b.pos[0] - a.pos[0], dy = b.pos[1] - a.pos[1], dz = b.pos[2] - a.pos[2];
  return dx * dx + dy * dy + dz * dz > teleportDistance_ * teleportDistance_;
}

void MotionBuffer::push(const MotionSample& s, uint64_t localNowMs) {
  const int64_t t = unwrap(s.senderMs);
  const double estimate = static_cast<double>(localNowMs) - static_cast<double>(t);
  if (!haveClock_) {
    offset_ = estimate;
    haveClock_ = true;
  } else {
    // Let the offset grow slowly (receiver clock faster than the sender's), but always accept a
    // smaller one at once: the fastest packet is the truth.
    offset_ += static_cast<double>(localNowMs - lastPushLocal_) * kDriftAllowanceMsPerS / 1000.0;
    offset_ = std::min(offset_, estimate);
  }
  lastPushLocal_ = localNowMs;

  // Out-of-order or duplicate (the state channel is unreliable and unsequenced): keep it in order.
  Entry e{t, s, false};
  auto it = std::upper_bound(samples_.begin(), samples_.end(), t, [](int64_t v, const Entry& x) { return v < x.t; });
  if (it != samples_.begin() && std::prev(it)->t == t) return;  // duplicate
  it = samples_.insert(it, e);
  if (it != samples_.begin()) it->jumpBefore = isJump(std::prev(it)->s, it->s);
  if (std::next(it) != samples_.end()) std::next(it)->jumpBefore = isJump(it->s, std::next(it)->s);

  // Forget what can no longer be shown.
  const int64_t render = static_cast<int64_t>(static_cast<double>(localNowMs) - offset_) - delayMs_;
  while (samples_.size() > 2 && samples_[1].t < render - kKeepMs) samples_.pop_front();
  while (samples_.size() > kMaxSamples) samples_.pop_front();
}

MotionFrame MotionBuffer::sample(uint64_t localNowMs) const {
  if (samples_.empty()) return {};
  const double render = static_cast<double>(localNowMs) - offset_ - delayMs_;

  const Entry& first = samples_.front();
  if (render <= static_cast<double>(first.t)) return frameOf(first.s);

  const Entry& last = samples_.back();
  if (render >= static_cast<double>(last.t)) {
    MotionFrame f = frameOf(last.s);
    const double ahead = render - static_cast<double>(last.t);
    if (samples_.size() >= 2 && !last.jumpBefore) {
      const Entry& prev = samples_[samples_.size() - 2];
      const double span = static_cast<double>(last.t - prev.t);
      if (span > 0) {
        const double dt = std::min(ahead, static_cast<double>(maxExtrapolateMs_));
        for (int i = 0; i < 3; ++i) f.pos[i] = last.s.pos[i] + static_cast<float>((last.s.pos[i] - prev.s.pos[i]) / span * dt);
        f.extrapolated = dt > 0;
      }
    }
    f.stale = ahead > static_cast<double>(maxExtrapolateMs_);
    return f;
  }

  // a.t <= render < b.t
  auto it = std::upper_bound(samples_.begin(), samples_.end(), render, [](double v, const Entry& x) { return v < static_cast<double>(x.t); });
  const Entry& b = *it;
  const Entry& a = *std::prev(it);
  if (b.jumpBefore) return frameOf(a.s);  // hold until the jump, then snap
  const float t = static_cast<float>((render - static_cast<double>(a.t)) / static_cast<double>(b.t - a.t));
  MotionFrame f = frameOf(a.s);
  for (int i = 0; i < 3; ++i) f.pos[i] = a.s.pos[i] + (b.s.pos[i] - a.s.pos[i]) * t;
  f.pitch = lerpAngle(a.s.pitch, b.s.pitch, t);
  f.yaw = lerpAngle(a.s.yaw, b.s.yaw, t);
  f.roll = lerpAngle(a.s.roll, b.s.roll, t);
  f.moveFlags = t < 0.5f ? a.s.moveFlags : b.s.moveFlags;
  f.weaponState = t < 0.5f ? a.s.weaponState : b.s.weaponState;
  return f;
}

void LocomotionTracker::reset() {
  hasAnchor_ = false;
  for (int i = 0; i < 3; ++i) anchorPos_[i] = 0.0f;
  anchorAt_ = 0;
  velFlags_ = 0;
  lastMovingAt_ = 0;
  lastMoveFlags_ = 0;
}

uint16_t LocomotionTracker::update(uint16_t rawFlags, const float pos[3], float yaw, bool stale, bool suppressed, uint64_t nowMs) {
  if (suppressed || stale) {
    reset();
    return 0;
  }

  constexpr uint16_t kDirMask = move::kForward | move::kBackward | move::kLeft | move::kRight;
  constexpr uint16_t kLocoMask = kDirMask | move::kWalking | move::kRunning;

  if ((rawFlags & kDirMask) != 0) {
    for (int i = 0; i < 3; ++i) anchorPos_[i] = pos[i];
    anchorAt_ = nowMs;
    hasAnchor_ = true;
    velFlags_ = 0;
    lastMovingAt_ = nowMs;
    lastMoveFlags_ = rawFlags;
    return rawFlags;
  }

  // Fallback when moveFlags carries no direction bits: estimate horizontal speed over an 80 ms
  // anchor window so frame-to-frame jitter and high FPS do not toggle walk <-> idle.
  if (!hasAnchor_ || nowMs < anchorAt_ || nowMs - anchorAt_ > kMaxGapMs) {
    for (int i = 0; i < 3; ++i) anchorPos_[i] = pos[i];
    anchorAt_ = nowMs;
    hasAnchor_ = true;
    velFlags_ = 0;
  } else {
    const float dx = pos[0] - anchorPos_[0];
    const float dy = pos[1] - anchorPos_[1];
    const float dist = std::sqrt(dx * dx + dy * dy);
    if (dist > kTeleportDist) {
      for (int i = 0; i < 3; ++i) anchorPos_[i] = pos[i];
      anchorAt_ = nowMs;
      velFlags_ = 0;
    } else {
      const uint64_t elapsed = nowMs - anchorAt_;
      if (elapsed >= kVelWindowMs || (velFlags_ == 0 && elapsed >= 16 && dist >= 10.0f)) {
        const float dt = static_cast<float>(elapsed) * 0.001f;
        const float spd = dist / dt;
        const bool wasMoving = (velFlags_ & kDirMask) != 0;
        if (spd > (wasMoving ? kStopSpeed : kStartSpeed)) {
          const float vx = dx / dt;
          const float vy = dy / dt;
          const float fwd = vx * std::sin(yaw) + vy * std::cos(yaw);
          const float lat = vx * std::cos(yaw) - vy * std::sin(yaw);
          uint16_t vf = 0;
          if (std::fabs(fwd) >= std::fabs(lat))
            vf |= (fwd >= 0.0f) ? move::kForward : move::kBackward;
          else
            vf |= (lat >= 0.0f) ? move::kRight : move::kLeft;
          const bool wasRunning = (velFlags_ & move::kRunning) != 0;
          vf |= (spd > (wasRunning ? kRunKeepSpeed : kRunStartSpeed)) ? move::kRunning : move::kWalking;
          velFlags_ = vf;
        } else {
          velFlags_ = 0;
        }
        for (int i = 0; i < 3; ++i) anchorPos_[i] = pos[i];
        anchorAt_ = nowMs;
      }
    }
  }

  uint16_t effective = static_cast<uint16_t>(rawFlags | velFlags_);
  if ((effective & kDirMask) != 0) {
    lastMovingAt_ = nowMs;
    lastMoveFlags_ = effective;
  } else if (lastMovingAt_ != 0 && nowMs >= lastMovingAt_ && (nowMs - lastMovingAt_) < kStopGraceMs) {
    effective = static_cast<uint16_t>((effective & ~kLocoMask) | (lastMoveFlags_ & kLocoMask));
  }
  return effective;
}

}  // namespace fo3coop
