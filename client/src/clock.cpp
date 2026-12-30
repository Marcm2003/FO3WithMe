#include "clock.h"

#include <cmath>

#include "fo3coop/log.h"

using namespace fo3coop;

namespace {

constexpr uint64_t kSendMs = 1000;
// A guest told once in a while, not every time, that their wait did not move the time.
constexpr uint64_t kRewindNoticeMs = 60000;

}  // namespace

void SharedClock::frame(uint64_t nowMs, bool active, bool isHost, const game::PlayerSnapshot& me, const SendFn& sendFn,
                        const NotifyFn& notify) {
  if (!active) return;
  if (isHost) {
    send(nowMs, me, sendFn);
    return;
  }
  // Not while a menu is open: a wait or sleep runs in its menu, and a guest's ends before it
  // follows the host's clock again.
  if (game::isAnyMenuOpen()) return;
  if (timePending_) followTime(nowMs, notify);
  if (skyPending_) followSky(me);
}

void SharedClock::send(uint64_t nowMs, const game::PlayerSnapshot& me, const SendFn& sendFn) {
  game::Clock c;
  if (!game::readClock(c)) return;
  const bool due = nowMs - sentAt_ >= kSendMs;
  const bool jumped = sentHour_ >= 0.0f && clockJumped(sentHour_, c.hour, sentScale_, nowMs - sentAt_);
  if (!due && !jumped) return;
  if (jumped) LOG_INFO("clock: the host's clock jumped to %.2f h (a wait or sleep here): telling the others now", c.hour);
  WorldClock m;
  m.gameHour = c.hour;
  m.daysPassed = c.daysPassed;
  m.timeScale = c.timeScale;
  m.worldspace = me.worldspaceId;
  m.weather = me.worldspaceId ? game::currentWeather() : 0;
  sentAt_ = nowMs;
  sentHour_ = c.hour;
  sentScale_ = c.timeScale;
  if (sendFn) sendFn(m);
}

void SharedClock::onClock(const WorldClock& c, uint64_t nowMs) {
  heard_ = c;
  heardAt_ = nowMs;
  timePending_ = true;
  skyPending_ = true;
}

void SharedClock::followTime(uint64_t nowMs, const NotifyFn& notify) {
  timePending_ = false;
  game::Clock mine;
  if (!game::readClock(mine)) return;
  if (std::fabs(mine.timeScale - heard_.timeScale) > 0.01f && game::setTimeScale(heard_.timeScale))
    LOG_INFO("clock: time scale %.1f, the host's", heard_.timeScale);
  const float host = hourLater(heard_.gameHour, heard_.timeScale, nowMs - heardAt_);
  const ClockStep s = followHostHour(mine.hour, host);
  if (s.kind == ClockStep::Kind::None) return;
  const bool forward = s.kind == ClockStep::Kind::Advance;
  const bool done = forward ? game::advanceClock(s.hours) : game::rewindClock(s.hours);
  if (s.hours < kClockJumpHours) return;
  LOG_INFO("clock: %s %.2f h to the host's %.2f h%s", forward ? "forward" : "back", s.hours, host, done ? "" : " (could not)");
  if (!forward && done && nowMs - rewindNoticeAt_ >= kRewindNoticeMs) {
    rewindNoticeAt_ = nowMs;
    if (notify) notify("Co-op: the time is the host's, so your clock went back to theirs.");
  }
}

void SharedClock::followSky(const game::PlayerSnapshot& me) {
  skyPending_ = false;
  const uint32_t mine = me.worldspaceId ? game::currentWeather() : 0;
  switch (sky_.step(heard_.worldspace, heard_.weather, me.worldspaceId, mine)) {
    case WeatherFollower::Step::None:
      break;
    case WeatherFollower::Step::Force:
      LOG_INFO("sky: the host's weather %08X at once (ours was %08X): %s", heard_.weather, mine,
               game::forceWeather(heard_.weather) ? "done" : "could not");
      break;
    case WeatherFollower::Step::Override:
      LOG_INFO("sky: changing to the host's weather %08X (ours is %08X): %s", heard_.weather, mine,
               game::overrideWeather(heard_.weather) ? "done" : "could not");
      break;
    case WeatherFollower::Step::Release:
      LOG_INFO("sky: in another worldspace than the host: our own weather again");
      release();
      break;
  }
}

void SharedClock::release() {
  if (sky_.held()) game::releaseWeather(sky_.held());
  sky_.released();
}

void SharedClock::beforeSave() {
  if (!sky_.held()) return;
  release();
  skyPending_ = true;  // held again on the next frame, after the save
}

void SharedClock::worldChanged() {
  sky_.reset();  // the save brought its own sky
  skyPending_ = true;
  timePending_ = heardAt_ != 0;
}

void SharedClock::reset() {
  release();
  sky_.reset();
  heard_ = WorldClock{};
  heardAt_ = 0;
  timePending_ = false;
  skyPending_ = false;
  sentAt_ = 0;
  sentHour_ = -1.0f;
}
