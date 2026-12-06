#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "fo3coop/downed.h"

// Downed instead of dead (0.2.3).
//
// While a teammate in the session is still up, the local player is marked essential, so a killing
// blow from anything (an enemy, a fall, a grenade) takes them down instead: Actor::Kill leaves an
// essential actor down (life state 6), out of the fight, ignored by enemies and unkillable.
// PlayerState carries pstate::kDowned, so teammates see them collapse. A teammate who crouches
// next to them for a moment helps them up; otherwise they get up after a while, next to a
// teammate when none is around. When every teammate is down too, nobody can help: the flag comes
// off and death is death, with the load menu as always.
//
// The flag is never saved: the save hook takes it off before the game writes and puts it back after.
class Downed {
public:
  // Gets the player to a teammate; false when they cannot be reached.
  using TeleportFn = std::function<bool(uint8_t slot)>;
  using NameFn = std::function<std::string(uint8_t slot)>;
  using NotifyFn = std::function<void(const std::string&)>;

  // `active`: in the world with the session live.
  void frame(uint64_t nowMs, bool active, bool inCutscene, const std::vector<fo3coop::DownedMate>& mates, const TeleportFn& teleport,
             const NameFn& nameOf, const NotifyFn& notify);

  bool down() const { return rules_.down(); }

  // Around every save (the save hook).
  void beforeSave();
  void afterSave();
  // A save was loaded or a new game started: the player and its base form are new. When the
  // session ends, the next frame (not active) gets the player up and takes the flag off.
  void worldChanged();

private:
  void setEssential(bool want);
  void getUp(const char* why);

  fo3coop::DownedRules rules_;
  bool flagOurs_ = false;          // we set the essential flag (it was off), so it is ours to clear
  bool clearedForSave_ = false;
  uint64_t lastLogAt_ = 0;
};
