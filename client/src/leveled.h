#pragma once
#include <cstdint>
#include <functional>
#include <vector>

#include "fo3coop/leveled_sync.h"
#include "fo3coop/protocol.h"

// Leveled actors look the same in every world: the host's pick for everyone (0.2.4).
//
// The host reads the leveled raiders, mutants and creatures loaded around it twice a second and
// announces each one's pick (the NPC or creature its leveled list gave it) as a LeveledPick world
// event, and again whenever it changes (a cell that resets levels them again). The server orders
// them and keeps them for players who join later. A guest's world takes the host's picks: the
// game's own leveling uses the host's pick instead of its roll whenever it levels one of them (a
// cell loading, a cell reset), and one it had already leveled with another pick (its save had)
// is leveled again with the host's, the way a cell reset does it: it leaves the world for a frame
// and comes back as the host's raider, with that raider's inventory. Corpses keep their look.
class SharedLeveled {
public:
  using ProposeFn = std::function<void(fo3coop::EventKind, std::vector<uint8_t>)>;
  // An actor leveled again here: whatever tracks it starts over.
  using RebuiltFn = std::function<void(uint32_t refId)>;

  // `active`: in the world, session live, not in a cutscene. `dialogNpc`: the NPC we are talking
  // to, if any, left as it is until the conversation ends.
  void frame(uint64_t nowMs, bool active, bool isHost, uint32_t dialogNpc, const ProposeFn& propose, const RebuiltFn& rebuilt);
  void onEvent(const fo3coop::EventCommit& e, bool isHost);

  // Another save or a new game loaded: every actor may have its own pick again in it.
  void worldChanged();
  // A new session.
  void reset();

private:
  void announce(const ProposeFn& propose);
  void take(uint32_t dialogNpc, const RebuiltFn& rebuilt);
  void logForced();

  fo3coop::LeveledTracker tracker_;
  uint64_t lastScanAt_ = 0;
  uint64_t lastTakeAt_ = 0;
};
