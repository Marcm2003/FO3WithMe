#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "fo3coop/downed.h"

// Downed instead of dead (0.2.3).
//
// While a teammate in the session is still up, a killing blow from anything (an enemy, a fall, a
// grenade) takes the local player down instead: the game's health-loss hook holds them at 1 health,
// and they lose moving, looking around, fighting, the Pip-Boy and activating. To the game they stay
// alive (not the essential "unconscious" state, which kept a player stuck once up, 2026-12-09), and
// every later blow is held the same way. PlayerState carries pstate::kDowned, so teammates see
// their puppet knocked out on the ground, with "Revive" to activate it. A teammate who uses a
// Stimpak on them (InteractOp::Revive) or crouches next to them for a moment gets them up;
// otherwise they get up after a while, next to a teammate when none is around. When every
// teammate is down too, nobody can help: a killing blow kills again, with the load menu as always.
//
// The controls go back before every save (the save hook) and off again after, so no save keeps them.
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
  // `slot` used a Stimpak on us: up now when we are down (true); false when we are not.
  bool revive(uint8_t slot, const NameFn& nameOf, const NotifyFn& notify);

  // Around every save (the save hook).
  void beforeSave();
  void afterSave();
  // A save was loaded or a new game started: whoever was down is not any more, and the controls
  // are the save's.
  void worldChanged();

private:
  void setGuard(bool want);
  void getUp(const char* why);

  fo3coop::DownedRules rules_;
  bool guard_ = false;
  uint64_t lastLogAt_ = 0;
};
