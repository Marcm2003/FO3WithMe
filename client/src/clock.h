#pragma once
#include <cstdint>
#include <functional>
#include <string>

#include "fo3coop/protocol.h"
#include "fo3coop/world_clock.h"
#include "game.h"

// The host's clock and sky for everyone (0.2.7).
//
// The host sends its game hour, time scale and weather once a second (WorldClock), and at once
// when its clock jumps because it waited or slept. A guest's game hour follows it the short way
// around the dial: the game's own clock update moves it forward (days roll over as they do), and
// a guest ahead of the host (they waited or slept themselves) goes back once their menu closes.
// While the guest is outside in the host's worldspace, the host's weather is held as their sky's
// override, the way `SetWeather id 1` does it, so their region never picks another one; the first
// time after a load it is forced at once. The override is taken out before every save and given
// back after, so no save keeps it.
class SharedClock {
public:
  using SendFn = std::function<void(const fo3coop::WorldClock&)>;
  using NotifyFn = std::function<void(const std::string&)>;

  // `active`: in the world, session live. The host sends; a guest follows what it last heard.
  void frame(uint64_t nowMs, bool active, bool isHost, const game::PlayerSnapshot& me, const SendFn& send, const NotifyFn& notify);
  void onClock(const fo3coop::WorldClock& c, uint64_t nowMs);

  void beforeSave();
  // Another save or a new game loaded.
  void worldChanged();
  // The session ended or a new one starts: our sky is its own again.
  void reset();

private:
  void send(uint64_t nowMs, const game::PlayerSnapshot& me, const SendFn& sendFn);
  void followTime(uint64_t nowMs, const NotifyFn& notify);
  void followSky(const game::PlayerSnapshot& me);
  void release();

  // Host.
  uint64_t sentAt_ = 0;
  float sentHour_ = -1.0f;
  float sentScale_ = 0;
  // Guest.
  fo3coop::WorldClock heard_;
  uint64_t heardAt_ = 0;
  bool timePending_ = false;
  bool skyPending_ = false;
  uint64_t rewindNoticeAt_ = 0;
  fo3coop::WeatherFollower sky_;
};
