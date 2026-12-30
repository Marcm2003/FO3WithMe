#pragma once
#include <cmath>
#include <cstdint>

namespace fo3coop {

// The host's clock and sky are everyone's (ROADMAP 0.2.7, M5 "time/weather/sleep from the host").
// The host sends its game hour, time scale and weather once a second, and at once when its clock
// jumps (it waited or slept). Every guest's hour follows it; while a guest is outside in the
// host's worldspace, so does the weather. A guest who waits or sleeps still heals, but their
// clock comes back to the host's once the menu closes.
//
// This is the bookkeeping, free of the game.

// Closer than this to the host's hour is the same time: the clocks run alike, and the message
// takes a moment to arrive (two game minutes are four real seconds at the usual time scale).
inline constexpr float kClockSlackHours = 2.0f / 60.0f;
// A step this big is a wait or sleep on one side, worth a line in the log.
inline constexpr float kClockJumpHours = 0.25f;

struct ClockStep {
  enum class Kind : uint8_t { None, Advance, Rewind };
  Kind kind = Kind::None;
  float hours = 0;
};

// How a guest whose game hour is `mine` follows the host's `host` hour (both 0..24): the short
// way around the dial, so a guest a little ahead goes back a little instead of a day forward.
inline ClockStep followHostHour(float mine, float host) {
  if (!std::isfinite(mine) || !std::isfinite(host)) return {};
  float d = std::fmod(host - mine, 24.0f);
  if (d >= 12.0f) d -= 24.0f;
  if (d < -12.0f) d += 24.0f;
  if (std::fabs(d) < kClockSlackHours) return {};
  return d > 0.0f ? ClockStep{ClockStep::Kind::Advance, d} : ClockStep{ClockStep::Kind::Rewind, -d};
}

// The host's hour `ms` milliseconds after it was read, at its time scale.
inline float hourLater(float hour, float timeScale, uint64_t ms) {
  const float h = hour + static_cast<float>(ms) * timeScale / 3600000.0f;
  return std::fmod(h, 24.0f);
}

// Whether the host's clock jumped between two readings `ms` apart, beyond what its time scale
// moves it: the host waited or slept, and the guests should hear at once.
inline bool clockJumped(float before, float after, float timeScale, uint64_t ms) {
  const ClockStep s = followHostHour(hourLater(before, timeScale, ms), after);
  return s.kind != ClockStep::Kind::None && s.hours >= kClockJumpHours;
}

// A guest's sky following the host's weather.
class WeatherFollower {
public:
  enum class Step : uint8_t {
    None,
    Force,     // at once: just loaded, or just outside together again
    Override,  // the sky changes to it over time, as the host's did
    Release,   // in another worldspace: the guest's own weather again
  };

  // Each time the host's weather is heard: `hostWs`, `myWs` the worldspaces (0 inside),
  // `hostWeather` the host sky's weather, `mine` ours.
  Step step(uint32_t hostWs, uint32_t hostWeather, uint32_t myWs, uint32_t mine) {
    if (hostWs == 0 || myWs == 0 || hostWeather == 0) return Step::None;  // someone inside: as it is
    if (hostWs != myWs) {
      fresh_ = true;
      if (!held_) return Step::None;
      return Step::Release;  // the caller releases held(), then calls released()
    }
    if (held_ == hostWeather) return Step::None;
    const bool force = fresh_ && mine != hostWeather;
    fresh_ = false;
    held_ = hostWeather;
    return force ? Step::Force : Step::Override;
  }

  // The weather we hold as the override, or 0.
  uint32_t held() const { return held_; }
  // Our override is gone (released, or taken out of a save): the next step sets it again.
  void released() { held_ = 0; }
  // Another save loaded or a new session: the first weather heard applies at once.
  void reset() {
    held_ = 0;
    fresh_ = true;
  }

private:
  uint32_t held_ = 0;
  bool fresh_ = true;
};

}  // namespace fo3coop
