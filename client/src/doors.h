#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <vector>

#include "fo3coop/door_sync.h"
#include "fo3coop/protocol.h"

// Doors shared between every world (0.2.2).
//
// Each player reads the doors loaded around them twice a second. A door that a player or an NPC
// moved there, to a resting state that is not the shared one, is announced as a DoorOpen world
// event. The server orders the announcements and keeps them for players who join later. The
// latest one for a door is how it rests for everyone: each world opens or closes its copy, the
// way the SetOpenState command does, as soon as it is loaded and not moving. The activators that
// open like a door (the Vault 101 gear door) count as doors.
class SharedDoors {
public:
  using ProposeFn = std::function<void(fo3coop::EventKind, std::vector<uint8_t>)>;

  // `active`: in the world, session live, not in a cutscene.
  void frame(uint64_t nowMs, bool active, const ProposeFn& propose);
  void onEvent(const fo3coop::EventCommit& e, uint8_t mySlot);

  // Another save or a new game loaded: every door moved this session applies again.
  void worldChanged();
  // A new session.
  void reset();

private:
  void scan(uint64_t nowMs, const ProposeFn& propose);
  void enforce(uint64_t nowMs);

  fo3coop::DoorTracker tracker_;
  std::map<uint32_t, uint8_t> tries_;
  uint64_t lastScanAt_ = 0;
  uint64_t lastEnforceAt_ = 0;
};
