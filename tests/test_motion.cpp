#include <cmath>
#include <cstdint>
#include <random>

#include <doctest/doctest.h>
#include "fo3coop/motion.h"
#include "fo3coop/protocol.h"

using namespace fo3coop;

namespace {

constexpr float kPi = 3.14159265358979f;

MotionSample at(uint32_t senderMs, float x, float y = 0, float yaw = 0, uint32_t cell = 0x1234, uint32_t ws = 0x3C) {
  MotionSample s;
  s.senderMs = senderMs;
  s.worldspace = ws;
  s.cell = cell;
  s.pos[0] = x;
  s.pos[1] = y;
  s.yaw = yaw;
  return s;
}

// A player walking +X at 300 units/s, sending every 50 ms.
float walkX(double senderMs) { return static_cast<float>(senderMs * 0.3); }

}  // namespace

TEST_CASE("motion: steady stream is interpolated exactly, 100 ms behind") {
  MotionBuffer mb(100, 250);
  const uint64_t latency = 40;
  for (uint32_t t = 0; t <= 2000; t += 50) mb.push(at(t, walkX(t)), t + latency);
  // Local 2000 + latency → sender time 2000 → rendered at sender 1900.
  for (uint64_t now = 1500; now <= 2040; now += 7) {
    const MotionFrame f = mb.sample(now);
    REQUIRE(f.valid);
    const double senderRender = static_cast<double>(now) - latency - 100;
    CHECK(f.pos[0] == doctest::Approx(walkX(senderRender)).epsilon(0.001));
    CHECK_FALSE(f.extrapolated);
  }
}

TEST_CASE("motion: arrival jitter does not reach the output") {
  MotionBuffer mb(100, 250);
  std::mt19937 rng(7);
  std::uniform_int_distribution<int> jitter(0, 45);
  uint64_t now = 0;
  float worst = 0;
  for (uint32_t t = 0; t <= 10000; t += 50) {
    now = t + 30 + jitter(rng);
    mb.push(at(t, walkX(t)), now);
    if (t > 1000) {
      // The fastest packet defines the offset (30 ms); output is the sender's path 100 ms back.
      const MotionFrame f = mb.sample(t + 30);
      worst = std::max(worst, std::fabs(f.pos[0] - walkX(static_cast<double>(t) - 100)));
    }
  }
  // Between two fastest packets the drift allowance (2 ms/s) lets the offset creep up a few ms, so
  // the delay is 100..110 ms instead of exactly 100: at 300 u/s that is at most 3 units behind.
  CHECK(worst < 0.3f * 10);
}

TEST_CASE("motion: late packets extrapolate for a while, then hold") {
  MotionBuffer mb(100, 250);
  for (uint32_t t = 0; t <= 1000; t += 50) mb.push(at(t, walkX(t)), t);
  // Packets stop. 100 ms later we are at the newest sample.
  MotionFrame f = mb.sample(1100);
  CHECK(f.pos[0] == doctest::Approx(walkX(1000)));
  f = mb.sample(1200);  // 100 ms ahead: extrapolated along the velocity
  CHECK(f.extrapolated);
  CHECK_FALSE(f.stale);
  CHECK(f.pos[0] == doctest::Approx(walkX(1100)));
  f = mb.sample(1600);  // far past the limit: held at the limit
  CHECK(f.stale);
  CHECK(f.pos[0] == doctest::Approx(walkX(1250)));
}

TEST_CASE("motion: heading turns the short way across +-pi") {
  MotionBuffer mb(0, 0);
  mb.push(at(0, 0, 0, kPi - 0.1f), 0);
  mb.push(at(100, 0, 0, -kPi + 0.1f), 100);
  const MotionFrame f = mb.sample(50);
  CHECK(std::fabs(std::fabs(f.yaw) - kPi) < 0.01f);  // through pi, not through 0
}

TEST_CASE("motion: roll turns the short way too (props)") {
  MotionBuffer mb(100, 250);
  MotionSample a = at(0, 0);
  a.roll = kPi - 0.1f;
  MotionSample b = at(100, 0);
  b.roll = -kPi + 0.1f;
  mb.push(a, 0);
  mb.push(b, 100);
  const MotionFrame f = mb.sample(150);  // sender 50: halfway
  REQUIRE(f.valid);
  CHECK(std::fabs(f.roll) == doctest::Approx(kPi).epsilon(0.001));
  CHECK(at(0, 0).roll == 0.0f);  // players never set it
}

TEST_CASE("motion: teleports and cell changes snap instead of sliding") {
  MotionBuffer mb(0, 0);
  mb.push(at(0, 0), 0);
  mb.push(at(50, 15), 50);
  mb.push(at(100, 20000), 100);  // fast travel
  CHECK(mb.sample(75).pos[0] == doctest::Approx(15));  // never halfway across the map
  CHECK(mb.sample(100).pos[0] == doctest::Approx(20000));

  MotionBuffer door(0, 0);
  door.push(at(0, 100, 0, 0, 0xA, 0), 0);  // interior cell A
  door.push(at(50, 110, 0, 0, 0xB, 0), 50);  // through a door into interior B, nearby coordinates
  CHECK(door.sample(25).cell == 0xAu);
  CHECK(door.sample(25).pos[0] == doctest::Approx(100));
  CHECK(door.sample(50).cell == 0xBu);
}

TEST_CASE("motion: no extrapolation across a teleport") {
  MotionBuffer mb(0, 250);
  mb.push(at(0, 0), 0);
  mb.push(at(50, 20000), 50);
  const MotionFrame f = mb.sample(200);
  CHECK(f.pos[0] == doctest::Approx(20000));
  CHECK_FALSE(f.extrapolated);
}

TEST_CASE("motion: the sender's clock wrapping around is seamless") {
  MotionBuffer mb(100, 250);
  const uint32_t start = 0xFFFFFF00u;  // wraps after 256 ms
  for (uint32_t i = 0; i <= 40; ++i) {
    const uint32_t sender = start + i * 50;  // unsigned wrap
    mb.push(at(sender, static_cast<float>(i) * 15.0f), 1000 + i * 50);
  }
  const MotionFrame f = mb.sample(1000 + 40 * 50);
  CHECK(f.pos[0] == doctest::Approx(38 * 15.0f));  // 100 ms = two samples back
}

TEST_CASE("motion: out-of-order and duplicate packets are tolerated") {
  MotionBuffer mb(0, 0);
  mb.push(at(0, 0), 0);
  mb.push(at(100, 30), 100);
  mb.push(at(50, 15), 101);   // late
  mb.push(at(100, 30), 102);  // duplicate
  CHECK(mb.size() == 3);
  CHECK(mb.sample(75).pos[0] == doctest::Approx(22.5f).epsilon(0.001));  // drift allowance: ~0.004 ms
}

TEST_CASE("motion: clock drift keeps the delay bounded") {
  // The receiver's clock runs 0.1 % faster than the sender's for ten minutes.
  MotionBuffer mb(100, 250);
  double local = 0;
  for (uint32_t t = 0; t <= 600000; t += 50) {
    local += 50 * 1.001;
    mb.push(at(t, walkX(t)), static_cast<uint64_t>(local) + 30);
  }
  const MotionFrame f = mb.sample(static_cast<uint64_t>(local) + 30);
  const double lagMs = (walkX(600000) - f.pos[0]) / 0.3;
  CHECK(lagMs > 90);
  CHECK(lagMs < 200);  // without drift handling it would be ~700 ms behind
}

TEST_CASE("motion: first sample is shown as is; clear forgets everything") {
  MotionBuffer mb;
  CHECK_FALSE(mb.sample(0).valid);
  mb.push(at(5000, 42), 10);
  const MotionFrame f = mb.sample(10);
  CHECK(f.valid);
  CHECK(f.pos[0] == doctest::Approx(42));
  mb.clear();
  CHECK_FALSE(mb.sample(10).valid);
}

TEST_CASE("locomotion: bridges brief flag drops and avoids high-fps walk-idle flicker") {
  LocomotionTracker loco;
  float pos[3] = {0, 0, 0};

  // Explicit forward running flags at t=0..200.
  for (uint64_t t = 0; t <= 200; t += 10) {
    pos[1] += 3.0f;
    const uint16_t flags = loco.update(move::kForward | move::kRunning, pos, 0.0f, false, false, t);
    CHECK((flags & move::kForward) != 0);
  }

  // Choppy packet gap / small hop drops direction flags for 100 ms: stride stays alive.
  for (uint64_t t = 210; t <= 300; t += 10) {
    const uint16_t flags = loco.update(0, pos, 0.0f, false, false, t);
    CHECK((flags & move::kForward) != 0);
    CHECK((flags & move::kRunning) != 0);
  }

  // Truly stopped for >= kStopGraceMs: drops cleanly back to idle.
  const uint16_t stopped = loco.update(0, pos, 0.0f, false, false, 360);
  CHECK((stopped & 0x000Fu) == 0);
}

TEST_CASE("locomotion: velocity fallback handles tiny frame steps and ignores teleports") {
  LocomotionTracker loco;
  float pos[3] = {0, 0, 0};

  // Steady movement at ~200 u/s (facing +Y) without moveFlags direction bits, sampled at 500 fps (2 ms).
  uint64_t t = 0;
  loco.update(0, pos, 0.0f, false, false, t);
  for (int i = 0; i < 60; ++i) {
    t += 2;
    pos[1] += 0.4f;
    loco.update(0, pos, 0.0f, false, false, t);
  }
  const uint16_t running = loco.update(0, pos, 0.0f, false, false, t + 2);
  CHECK((running & move::kForward) != 0);
  CHECK((running & move::kRunning) != 0);

  // Teleport does not look like a sprint.
  LocomotionTracker warp;
  float a[3] = {0, 0, 0};
  float b[3] = {5000, 0, 0};
  warp.update(0, a, 0.0f, false, false, 0);
  const uint16_t afterWarp = warp.update(0, b, 0.0f, false, false, 90);
  CHECK((afterWarp & 0x000Fu) == 0);

  // Stale immediately zeroes locomotion.
  CHECK(loco.update(move::kForward | move::kRunning, pos, 0.0f, true, false, t + 10) == 0);
}
