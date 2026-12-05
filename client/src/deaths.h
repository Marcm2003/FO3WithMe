#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <vector>

#include "fo3coop/death_sync.h"
#include "fo3coop/protocol.h"
#include "game.h"

// Deaths shared from every world (0.2.2).
//
// NpcSync carries the host's NPCs to the guests, deaths included, but only for the NPCs around
// the host right now, and nothing goes the other way: an NPC dead in a guest's save (a story
// death like Jonas in Vault 101, or one the guest killed before the session) stayed alive for
// the host. Here every player announces the corpses around them as an ActorDead world event,
// the server orders and keeps them (so whoever joins later gets them too), and everyone kills
// the announced NPCs that are still alive in their world as soon as they are loaded. Deaths
// only add up: nothing is ever resurrected. Our own living companion is left alone.
class SharedDeaths {
public:
  using ProposeFn = std::function<void(fo3coop::EventKind, std::vector<uint8_t>)>;

  // `active`: in the world, session live, not in a cutscene.
  void frame(uint64_t nowMs, bool active, const game::PlayerSnapshot& me, uint32_t localDialogNpc, const ProposeFn& propose);
  void onEvent(const fo3coop::EventCommit& e, uint8_t mySlot);

  // Another save or a new game loaded: every death announced this session applies again.
  void worldChanged();
  // A new session.
  void reset();

private:
  void scan(uint64_t nowMs, const game::PlayerSnapshot& me, const ProposeFn& propose);
  void enforce(uint64_t nowMs, uint32_t localDialogNpc);

  struct Attempt {
    uint8_t tries = 0;
    uint64_t at = 0;
  };

  fo3coop::DeathTracker tracker_;
  std::map<uint32_t, Attempt> attempts_;
  uint64_t lastScanAt_ = 0;
  uint64_t lastEnforceAt_ = 0;
};
