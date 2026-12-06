#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <vector>

#include "fo3coop/death_sync.h"
#include "fo3coop/protocol.h"

// Deaths shared from every world (0.2.2).
//
// NpcSync carries the host's NPCs to the guests, deaths included, but only for the NPCs around
// the host right now, and nothing goes the other way: an NPC dead in a guest's save (a story
// death like Jonas in Vault 101, or one the guest killed before the session) stayed alive for
// the host. Here every player announces each corpse around them as an ActorDead world event the
// moment they see it, with the player who landed the last hit. The server orders the
// announcements and keeps them (so whoever joins later gets them too), and everyone kills the
// announced NPCs still alive in their world on the next frame if they are loaded, or as soon as
// they load, crediting that player (XP, karma), where it fell in the world that announced it
// (0.2.3), so the corpse lies in the same place for everyone. Deaths only add up: nothing is ever
// resurrected. Our own living companion is left alone.
class SharedDeaths {
public:
  using ProposeFn = std::function<void(fo3coop::EventKind, std::vector<uint8_t>)>;
  using PuppetRefFn = std::function<uint32_t(uint8_t slot)>;

  // `active`: in the world, session live, not in a cutscene.
  void frame(uint64_t nowMs, bool active, uint8_t mySlot, uint32_t localDialogNpc, const PuppetRefFn& puppetRefOf,
             const ProposeFn& propose);
  void onEvent(const fo3coop::EventCommit& e, uint8_t mySlot);

  // Another save or a new game loaded: every death announced this session applies again.
  void worldChanged();
  // A new session.
  void reset();

private:
  void scan(const ProposeFn& propose);
  void enforce(uint64_t nowMs, uint8_t mySlot, uint32_t localDialogNpc, const PuppetRefFn& puppetRefOf);

  struct Attempt {
    uint8_t tries = 0;
    uint64_t at = 0;
  };

  fo3coop::DeathTracker tracker_;
  std::map<uint32_t, Attempt> attempts_;
  std::map<uint32_t, fo3coop::PropPlace> fellAt_;  // where it fell in the world that announced it
  uint64_t lastScanAt_ = 0;
};
